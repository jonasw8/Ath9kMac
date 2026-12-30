"""IORegistry sintético para a confirmação de eventos em hardware."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"scripts"))
import eventos as e


def sample(n=0, device="142", **change):
    values = dict.fromkeys(e.ciclos.fields, 0)
    values.update(dict.fromkeys(e.KEYS, 0))
    values.update(Ath9kDriverVersion="1.0.0", Ath9kChipset="AR9287",
                  Ath9kStationLink="Yes", Ath9kFamilyDMAActive="Yes",
                  Ath9kFamilyChannel=1, Ath9kFamilyProgrammedWidthMHz=40,
                  Ath9kFamilyBuffersRetained="No", Ath9kFamilyPeriodicIQActive="No",
                  Ath9kFamilyRequestedPowerTwiceDb=20, Ath9kFamilyPowerCeilingTwiceDb=20,
                  Ath9kFamilyDescriptorCeilingTwiceDb=8, Ath9kFamilyTXConfiguredDepth=1,
                  Ath9kFamilyTXAggregateDepth=1, Ath9kFamilyDMAPoolBytes=12345,
                  Ath9kStationEthernetTXBytes=n, Ath9kStationEthernetRXBytes=2*n,
                  Ath9kSecret="not-visible")
    for key in e.FLAGS+("BTWirePriority",):
        values["Ath9kFamily"+key] = "No"
    values.update({"Ath9kFamily"+k: v for k, v in change.items()})
    raw = "<class Ath9kPCIDevice, id 0x"+device+", active>\n"
    return e.parse(raw+"\n".join('"'+k+'" = '+str(v) for k, v in values.items()))


a = sample()
events = {"csa": dict(ChannelSwitches=1, ChannelSwitchPreserved=1, PreservedSequences=1, PreservedResumes=1, Channel=6),
          "cancelamento": dict(ChannelSwitchCancelled=1, LocalRetunes=1),
          "potencia": dict(LocalRetunes=1, PreservedResumes=1, PowerCeilingTwiceDb=10),
          "repouso": dict(SleepCount=1, ResumeCount=1, ResumeLinks=1),
          "roaming": dict(Roams=1, AssociationSerial=1)}
for mode, state in events.items():
    b = sample(50, **state)
    assert e.evaluate(mode, [a, a])[0] == 2
    assert e.evaluate(mode, [a, b, b])[0] == 2
    code, report = e.evaluate(mode, [a, b, sample(60, **state)])
    assert code == 0 and report["trafego_apos_evento"] == dict(TXBytes=10, RXBytes=20)
    assert "not-visible" not in str(report)
    assert e.evaluate(mode, [a, b, sample(70, TXQuiet="Yes", **state)])[0] == 1
    assert e.evaluate(mode, [a, b, sample(60, DMARecoveries=1, **state)])[0] == 1
    assert e.evaluate(mode, [a, b, sample(60, TXQuiet="Yes", **state), sample(70, **state)])[0] == 2
for mode, extras in (("csa", dict(ChannelSwitchPreserved=0)), ("potencia", dict(ProgrammedWidthMHz=20)),
                     ("repouso", dict(ResumeCount=2)), ("cancelamento", dict(ChannelSwitches=1))):
    state = dict(events[mode], **extras)
    assert e.evaluate(mode, [a, sample(20, **state), sample(40, **state)])[0] == 1
for kind, start, state in [
        ("restauracao", sample(PowerCeilingTwiceDb=10), dict(PowerRestorations=1)),
        ("largura", sample(), dict(ProgrammedWidthMHz=20))]:
    state.update(LocalRetunes=1, PreservedResumes=1)
    assert e.evaluate(kind, [start, sample(5, **state), sample(7, **state)])[0] == 0
    state["AssociationSerial"] = 1
    assert e.evaluate(kind, [start, sample(5, **state), sample(7, **state)])[0] == 1
for reject in (lambda: sample(DescriptorCeilingTwiceDb=22),
               lambda: e.evaluate("csa", [a, sample(device="55")]),
               lambda: e.evaluate("csa", [a, sample(4, ChannelSwitches=1), sample(5)])):
    try:
        reject()
    except ValueError:
        continue
    raise AssertionError("invalid sample accepted")
for kind in ("csa", "cancelamento", "potencia"):
    bad = dict(events[kind], AssociationSerial=1)
    assert e.evaluate(kind, [a, sample(20, **bad), sample(40, **bad)])[0] == 1
chain = dict(PreservedSequences=1, PreservedResumes=1, ChannelSwitches=2, ChannelSwitchPreserved=2, Channel=11)
assert e.evaluate("csa", [a, sample(20, **chain), sample(40, **chain)])[0] == 0
chain["ChannelSwitchPreserved"] = 1
assert e.evaluate("csa", [a, sample(20, **chain), sample(40, **chain)])[0] == 1
print("Eventos b8 OK. CSA, cancellation, power, roaming, sleep, post-event traffic, stale counters and errors")
