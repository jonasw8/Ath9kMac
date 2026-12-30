from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"scripts"))
from historico import report, decode

base = '''"Ath9kDriverVersion" = "1.0.0"
"Ath9kChipset" = "AR9287"
"Ath9kFamilyTraceCaptures" = 1
"Ath9kFamilyTraceReason" = "family-tx-no-progress"
"Ath9kFamilyTXQGeneration" = 15
"Ath9kFamilyTXQValid" = Yes
"Ath9kStationSSID" = "REDE-PRIVADA"
'''
last="2501,15,4,255,16,0,0,0,0,0,0"
row="1001,15,1,0,0,3,8,0,0,135,0"
snap = base+'"Ath9kFamilyTraceFrozen" = "'+(row+"|")*63+last+'"\n'
live = base+'"Ath9kFamilyTraceLive" = "1002,16,3,1,16,1,1,0,0,128,1"'
data = report(snap)
assert len(data["eventos"])==64 and data["eventos"][0]["fila"]=="BE"
assert data["eventos"][-1]["tipo"]=="falha" and data["fila_dma"]["Valid"]=="Yes"
assert "REDE-PRIVADA" not in str(data) and "aviso" in report(base)
assert "fila_dma" not in report(snap.replace("Generation\" = 15","Generation\" = 14"))
assert report(live,True)["eventos"][0]["fila"]=="RX alta"
assert decode("11,1,5,3,6,0,1,0,0,27,0")[0]["tipo"]=="envio_BAR"
for sample in (snap+base,snap.replace(last,row),snap.replace(last,row+"|"+last),
               snap.replace(last,"5,1"),snap.replace(last,last.replace("255","0")),
               snap.replace(row,row.replace(",8,0,",",8,9,"))):
    try:
        report(sample)
    except ValueError:
        continue
    raise AssertionError("invalid trace accepted")
print("b5: trace bounds, device selection, DMA generation and privacy passed")
