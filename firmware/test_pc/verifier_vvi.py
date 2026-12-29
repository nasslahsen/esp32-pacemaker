"""Scénarios de test du mode VVI exécutés sur PC avec le harnais.

Usage : python verifier_vvi.py <programme> [commande à envoyer au démarrage ...]
"""
import subprocess, sys
EXE = sys.argv[1] if len(sys.argv) > 1 else "./etape3_vvi.exe"
REGLAGES = [f"0:{c}" for c in sys.argv[2:]]

def lancer(duree, *cmds):
    out = subprocess.run([EXE, str(duree), "0:traces 1", *REGLAGES, *cmds], capture_output=True, text=True).stdout
    ev = [(int(l.split(",")[0]), l.strip()[-1]) for l in out.splitlines() if l.strip()[-2:] in (",S", ",P")]
    return out, ev

def resume(ev, t0=0):
    ev = [e for e in ev if e[0] >= t0]
    s = sum(1 for e in ev if e[1] == "S"); p = sum(1 for e in ev if e[1] == "P")
    rr = sorted({b[0] - a[0] for a, b in zip(ev, ev[1:])})
    return s, p, rr

ok = True
def verifier(nom, cond, detail):
    global ok
    ok &= cond
    print(("OK    " if cond else "ECHEC ") + nom + " : " + detail)

out, ev = lancer(12000)                                   # cœur 75 bpm, stimulation 60 bpm
s, p, rr = resume(ev, 2000)
verifier("rythme normal 75 bpm -> stimulation inhibee", p == 0 and s >= 12, f"{s} S, {p} P, RR {rr} ms")

out, ev = lancer(12000, "0:mode_coeur asystolie")
s, p, rr = resume(ev, 2000)
verifier("asystolie -> stimulation a 60 bpm", s == 0 and p >= 9 and set(rr) <= {1000}, f"{s} S, {p} P, RR {rr} ms")
verifier("asystolie -> alarme pause", "#ALARME ON" in out, "LED jaune allumee" if "#ALARME ON" in out else "pas d'alarme")
durees = {l.split("duree ")[1] for l in out.splitlines() if l.startswith("#STIM")}
verifier("largeur d'impulsion", durees == {"1.0 ms"}, f"{durees}")

out, ev = lancer(15000, "0:coeur 40")                     # bradycardie
s, p, rr = resume(ev, 3000)
verifier("bradycardie 40 bpm -> stimulation, RR <= 1000 ms", p >= 9 and max(rr) <= 1002, f"{s} S, {p} P, RR {rr} ms")

out, ev = lancer(15000, "0:mode_coeur bloc")              # 1 battement sur 3 manque
s, p, rr = resume(ev, 3000)
verifier("bloc -> battements + stimulations, RR <= 1000 ms", s > 0 and p > 0 and max(rr) <= 1002, f"{s} S, {p} P, RR {rr} ms")

out, ev = lancer(12000, "0:freq 80", "0:mode_coeur asystolie")
s, p, rr = resume(ev, 2000)
verifier("freq 80 -> intervalle 750 ms", set(rr) <= {750}, f"RR {rr} ms")

out, _ = lancer(500, "0:freq 300", "0:seuil 10", "0:refr 900", "0:mode_coeur xyz", "0:freq 30x", "0:seuil abc", "0:freq 70")
erreurs = out.count("# ERREUR"); oks = out.count("# OK freq 70")
verifier("commandes serie controlees", erreurs == 6 and oks == 1, f"{erreurs} refus, freq 70 acceptee : {bool(oks)}")
sys.exit(0 if ok else 1)
