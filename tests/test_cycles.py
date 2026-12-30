from pathlib import Path
import runpy
c=runpy.run_path(str(Path(__file__).resolve().parents[1]/"scripts/ciclos.py"))
def sample(n=0,link="Yes",id="123",faults=0):
    props={"Ath9kFamily"+key:n for key in c["counts"]}
    for name in c["faults"]+("CalibrationRecoveryAttempts",):
        props["Ath9kFamily"+name]=faults
    props.update(Ath9kFamilyRXWindowBytes=0,Ath9kFamilyRXWindowPeakBytes=4000,Ath9kFamilyDMAPoolBytes=8000,
                 Ath9kFamilyChannel=1,Ath9kDiagnosticResetGeneration=5,Ath9kFamilyPeriodicIQActive="No",
                 Ath9kDriverVersion="1.0.0",Ath9kStationLink=link,Ath9kChipset="AR9287",
                 Ath9kFamilyProgrammedWidthMHz=20,Ath9kFamilyBuffersRetained="No",Ath9kFamilyDMAActive=link,Ath9kSecret="private")
    raw="<class Ath9kPCIDevice, id 0x"+id+", active>\n"
    return c["parse"](raw+"\n".join('"'+k+'" = '+str(v) for k,v in props.items()))
a=sample()
report=c["compare"](a,a,sample(30))
assert report["retomadas_com_link_em_dia"] and report["delta"]["ResumeLinks"]==30 and "private" not in str(report)
assert not c["compare"](a,a,sample(2,"No"))["retomadas_com_link_em_dia"]
assert c["compare"](a,a,sample(2,faults=1))["falhas_ou_recuperacoes"]==8
assert not c["compare"](a,a,a)["retomadas_com_link_em_dia"]
r=sample()
r[1]["CalibrationRecoveries"]=1
assert c["compare"](a,a,r)["falhas_ou_recuperacoes"]==1
for item in (sample(0),sample(31,id="aaa")):
    try:c["compare"](a,sample(1),item)
    except ValueError:continue
    raise AssertionError("window crossing reset accepted")
v=c["compare"](a,a,a)
assert c["iq_result"](v,False,1)[0]==2
v["delta"].update(PeriodicIQUpdated=2,PeriodicCalibrationRuns=2)
assert c["iq_result"](v,False,1)[0]==0
assert c["iq_result"](v,True,1)[0]==1
assert c["iq_result"](v,False,6)[0]==2
v["delta"]["PeriodicIQRetained"]=1
assert c["iq_result"](v,False,1)[0]==2
v["delta"]["CalibrationRecoveryAttempts"]=1
assert c["iq_result"](v,False,1)[0]==1
v["delta"]["CalibrationRecoveryAttempts"]=0
v["delta"]["PeriodicIQRetained"]=0
v["iq_ativa"]=True
assert c["iq_result"](v,False,1)==(2,"ciclo_parcial")
v["iq_ativa"]=False
v["delta"]["RXWindowFailures"]=1
assert c["iq_result"](v,False,1)[0]==1
assert v["memoria_bytes"]["RXWindowBytes"]==0
# Exercise the CLI without reading the host registry or waiting in real time.
import sys,io,contextlib,json
from unittest.mock import patch
def simulate(mode):
    clock=[0]
    def advance(n):clock[0]+=n
    def read():
        t=clock[0]
        identity,values,linked,pool,active=sample()
        values["PeriodicCalibrationRuns"]=values["PeriodicIQUpdated"]=t//1200
        if mode=="reset" and t>=20:identity=(*identity[:-1],"6")
        if mode=="drop" and t==100:linked=False
        return identity,values,linked,pool,active
    out=io.StringIO()
    with patch.dict(c["main"].__globals__,read=read),patch("time.sleep",advance),patch("time.monotonic",lambda:clock[0]),patch.object(sys,"argv",["ciclos.py","2700","--calibracao"]),contextlib.redirect_stdout(out):
        rc=c["main"]()
    return rc,json.loads(out.getvalue().splitlines()[-1])["calibracao"]
assert simulate("ok")== (0,"aprovado")
assert simulate("drop")== (1,"falha")
try:simulate("reset")
except ValueError:pass
else:raise AssertionError("reset crossed the IQ window")
print("Cycles observer: test epochs, counter reset, DMA state and failure reporting passed")
