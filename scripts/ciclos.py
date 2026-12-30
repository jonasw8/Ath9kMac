"""Observa associações e ciclos de repouso no IORegistry. Não altera a rede ou a energia."""
import argparse
import json
import re
import subprocess
import time

faults = ("TXTimeouts", "TXTransportErrors", "TXRecoveries", "DMARecoveries", "IRQFaults",
          "CalibrationRecoveries", "HealthRecoveries", "IRQRecoveries")
counts = ("AssociationSerial", "SleepCount", "ResumeCount", "ResumeLinks") + faults + (
    "RXWindowFailures", "RXWindowFrees", "APWaits", "APReturns",
    "CalibrationRecoveryAttempts", "PeriodicCalibrationRuns", "PeriodicIQRetries",
    "PeriodicIQUpdated", "PeriodicIQRetained", "PeriodicIQFaults")
fields = {"Ath9kFamily"+s for s in counts+("BuffersRetained", "DMAActive")}
gauges=("RXWindowBytes","RXWindowPeakBytes","DMAPoolBytes")
fields.update("Ath9kFamily"+k for k in gauges)
fields.update(("Ath9kFamilyChannel","Ath9kDiagnosticResetGeneration","Ath9kFamilyPeriodicIQActive",
               "Ath9kFamilyProgrammedWidthMHz","Ath9kDriverVersion", "Ath9kChipset", "Ath9kStationLink"))

def parse(raw):
    services = re.findall(r'<class Ath9kPCIDevice, id (0x[0-9a-fA-F]+),', raw)
    if len(services) != 1:
        raise ValueError("É necessária exatamente uma Ath9kPCIDevice")
    row = {}
    for key, val in re.findall(r'"(Ath9k\w+)"\s*=\s*([^\n]+)',raw):
        if key not in fields:
            continue
        if key in row:
            raise ValueError("Leitura ambígua")
        row[key] = val.strip().strip('"')
    if row.get("Ath9kDriverVersion") != "1.0.0":
        raise ValueError("Este monitor requer a kext 1.0.0 carregada")
    if fields-set(row):
        raise ValueError("Contadores incompletos")
    if row["Ath9kFamilyBuffersRetained"] != "No":
        raise ValueError("Buffers DMA retidos")
    data = {k:int(row["Ath9kFamily"+k]) for k in counts}
    if min(data.values()) < 0:
        raise ValueError("Contador negativo")
    linked = row["Ath9kStationLink"]=="Yes" and row["Ath9kFamilyDMAActive"]=="Yes"
    pool={k:int(row["Ath9kFamily"+k]) for k in gauges}
    if (min(pool.values())<0 or pool["RXWindowBytes"]>pool["RXWindowPeakBytes"]
        or (linked and not pool["DMAPoolBytes"])):
        raise ValueError("Estado incoerente de memória")
    if row["Ath9kFamilyPeriodicIQActive"] not in ("Yes","No"):
        raise ValueError("Estado de IQ desconhecido")
    identity=(services[0],row["Ath9kChipset"],row["Ath9kFamilyProgrammedWidthMHz"],
              row["Ath9kFamilyChannel"],row["Ath9kDiagnosticResetGeneration"])
    return identity,data,linked,pool,row["Ath9kFamilyPeriodicIQActive"]=="Yes"

def read():
    return parse(subprocess.check_output(["/usr/sbin/ioreg","-r","-l","-w","0","-c","Ath9kPCIDevice"],
                                         text=True,errors="replace",timeout=15))

def compare(first,prev,now):
    if first[0][:2]!=now[0][:2] or any(now[1][k]<prev[1][k] for k in counts):
        raise ValueError("Mudança de dispositivo ou reinício dos contadores")
    d={k:now[1][k]-first[1][k] for k in counts}
    observed=bool(d["SleepCount"] or d["ResumeCount"] or d["ResumeLinks"])
    complete=bool(observed and now[2] and d["SleepCount"]==d["ResumeCount"]==d["ResumeLinks"])
    return dict(placa=first[0][1],link=now[2],delta=d,retomadas_com_link_em_dia=complete,
                ciclos_observados=observed,memoria_bytes=now[3],iq_ativa=now[4],
                falhas_ou_recuperacoes=sum(d[k] for k in faults))

def iq_result(report, lost, gap):
    d=report["delta"]
    if (lost or not report["link"] or d["AssociationSerial"] or
        report["falhas_ou_recuperacoes"] or d["CalibrationRecoveryAttempts"] or
        d["PeriodicIQFaults"] or d["RXWindowFailures"] or d["APWaits"]):
        return 1, "falha"
    if report["iq_ativa"]:return 2, "ciclo_parcial"
    if gap>5 or report["ciclos_observados"]:
        return 2, "janela_interrompida"
    if d["PeriodicIQUpdated"]<2 or d["PeriodicCalibrationRuns"]<2:
        return 2, "amostras_insuficientes"
    if d["PeriodicIQRetained"]:
        return 2, "coeficientes_anteriores_reutilizados"
    if d["PeriodicIQUpdated"]!=d["PeriodicCalibrationRuns"]:
        return 2, "ciclo_parcial"
    return 0, "aprovado"

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("segundos",type=int,nargs="?",default=3600)
    parser.add_argument("--calibracao", action="store_true",
                         help="Avalia duas atualizações de IQ em AR9287 de 20 MHz, sem repouso")
    args=parser.parse_args()
    if not 5<=args.segundos<=86400:
        parser.error("Use de 5 a 86400 segundos")
    first=prev=read()
    if not first[2]:
        raise ValueError("Comece com a placa conectada")
    if args.calibracao and first[4]:
        raise ValueError("Aguarde o fim da calibração em andamento antes de iniciar")
    if args.calibracao and (not first[0][1].startswith("AR9287") or first[0][2]!="20"):
        raise ValueError("O modo de IQ requer uma AR9287 em 20 MHz")
    started=last=time.monotonic()
    deadline=started+args.segundos
    lost=False
    gap=0.0
    while True:
        time.sleep(1)
        now=read()
        if args.calibracao and now[0]!=first[0]:
            raise ValueError("Mudança de placa, canal, largura ou geração de reset")
        report=compare(first,prev,now)
        current=time.monotonic()
        gap=max(gap,current-last)
        last=current
        lost=lost or not now[2]
        done=current>=deadline
        if args.calibracao:
            result,state=iq_result(report,lost,gap)
            report.update(calibracao=state if done else "em_andamento",
                          houve_queda=lost,maior_intervalo_s=round(gap,3))
            if done:
                print(json.dumps(report,ensure_ascii=False),flush=True)
                return result
        if done or prev!=now or (args.calibracao and current-started<2):
            report["segundos"]=round(args.segundos+time.monotonic()-deadline,2)
            print(json.dumps(report,ensure_ascii=False),flush=True)
        prev=now
        if done:
            if (not report["link"] or report["falhas_ou_recuperacoes"]
                or report["delta"]["CalibrationRecoveryAttempts"] or report["delta"]["RXWindowFailures"]):
                return 1
            if not report["ciclos_observados"]:
                return 2  # Nenhum ciclo de repouso observado.
            return int(not report["retomadas_com_link_em_dia"])

if __name__=="__main__":
    try:
        raise SystemExit(main())
    except (OSError,subprocess.SubprocessError,ValueError) as error:
        raise SystemExit("Janela rejeitada. "+str(error))
