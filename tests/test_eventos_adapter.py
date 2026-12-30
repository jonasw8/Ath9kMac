"""Reproduz no coletor os contadores do adaptador simulado. Não acessa o IORegistry."""
import csv
from pathlib import Path
import sys
from collections import Counter

root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'scripts'))
import eventos as e

mapping={'csa':'csa','potencia':'potencia','cancelamento':'cancelamento','cancelarSemPausa':'cancelamento','cadeia':'csa',
         'restaurar':'restauracao','retirar40':'largura','retirar40SemPais':'largura',
         'cancelarSemPais':'cancelamento','persistirSemPais':'cancelamento'}
def sample(row,step,reconnect=False):
    r={k:int(v) for k,v in row.items() if v.isdecimal()}
    # Radio and event counters come from the C++ model. Match the rest to
    # the collector fixture, with synthetic bidirectional traffic after the event.
    initial=10 if row['caso']=='restaurar' else 20
    values=dict.fromkeys(e.ciclos.fields,0)
    values.update(dict.fromkeys(e.KEYS,0))
    values.update(Ath9kDriverVersion='1.0.0',Ath9kChipset=row['pci'],
      Ath9kStationLink='Yes',Ath9kFamilyDMAActive='Yes',Ath9kFamilyBuffersRetained='No',
      Ath9kFamilyPeriodicIQActive='No',Ath9kFamilyDMAPoolBytes=8192,
      Ath9kFamilyTXConfiguredDepth=1,Ath9kFamilyTXAggregateDepth=1,
      Ath9kFamilyChannel=r['canalFinal'] if step else r['canalInicial'],
      Ath9kFamilyProgrammedWidthMHz=r['larguraFinal'] if step else r['larguraInicial'],
      Ath9kFamilyRequestedPowerTwiceDb=r['pedido'],
      Ath9kFamilyPowerCeilingTwiceDb=r['hal'] if step else initial,
      Ath9kFamilyDescriptorCeilingTwiceDb=r['desc'] if step else initial,
      Ath9kDiagnosticResetGeneration=3+(r['deltaGeracao'] if step else 0),
      Ath9kFamilyAssociationSerial=r['serial1']+int(reconnect) if step else r['serial0'],
      Ath9kFamilyChannelSwitches=r['trocas'] if step else 0,
      Ath9kFamilyChannelSwitchPreserved=r['preservadas'] if step else 0,
      Ath9kFamilyChannelSwitchCancelled=r['canceladas'] if step else 0,
      Ath9kFamilyLocalRetunes=r['locais'] if step else int(row['caso']=='restaurar'),
      Ath9kFamilyPreservedResumes=r['reativacoes'] if step else int(row['caso']=='restaurar'),
      Ath9kFamilyPreservedSequences=r['sequencias'] if step else 0,
      Ath9kFamilyPowerRestorations=r['restauracoes'] if step else 0,
      Ath9kStationEthernetRXBytes=step*3000,Ath9kStationEthernetTXBytes=step*1500)
    for flag in e.FLAGS+('BTWirePriority',):values['Ath9kFamily'+flag]='No'
    return e.parse('<class Ath9kPCIDevice, id 0x142, active>\n'+'\n'.join('"'+k+'" = '+str(v) for k,v in values.items()))

def test(r,reconnect):
    return e.evaluate(mapping[r['caso']],[sample(r,i,reconnect) for i in range(3)])

source=Path(sys.argv[1])
dest=Path(sys.argv[2])
counts=Counter()
with source.open() as f,dest.open("w",newline="",encoding="utf-8-sig") as out:
    w=csv.writer(out,delimiter=";")
    w.writerow("PCI GHz rede caso serial_antes serial_depois TX_posterior RX_posterior codigo resultado controle_reassociacao".split())
    for r in csv.DictReader(f,delimiter=";"):
        if r["caso"] not in mapping:continue
        assert r["link"]=="1" and r["retomando"]==r["pausa"]==r["pendente"]==r["erro"]=="0"
        code,report=test(r,False)
        control,_=test(r,True)
        assert code==0 and control==1,(r,report,control)
        t=report["trafego_apos_evento"]
        assert t["TXBytes"]==1500 and t["RXBytes"]==3000
        counts[(r['caso'],code,control)]+=1
        w.writerow([r['pci'],r['ghz'],r['rede'],r['caso'],r['serial0'],r['serial1'],t['TXBytes'],t['RXBytes'],code,report['resultado'],control])
assert sum(counts.values())==456 and len(counts)==10
print("b8: 456 preserved events accepted and 456 unexpected reassociations rejected")
for k,n in counts.items():print(k[0],n,"saída",k[1],"controle",k[2])
