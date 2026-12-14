"""Summarize the sanitized outputs of run-mnld.py without parsing coordinates."""
import csv
import sys
from pathlib import Path
from statistics import median

def summary(path):
    rows=list(csv.DictReader(path.open()))
    gga=[r for r in rows if r["sentence"]=="GGA"]
    good=[r for r in gga if r["quality"] in ("1","2","3","4","5") and int(r["used_count"] or "0")>=4]
    rmc=[r for r in rows if r["sentence"]=="RMC" and r["status"]=="A"]
    threed=[r for r in rows if r["sentence"]=="GSA" and r["fix_type"]=="3"]
    tracked=[r for r in rows if r["sentence"]=="GSV" and float(r["cn0_dbhz"] or "0")>0]
    used=[int(r["used_count"]) for r in good]
    hdop=[float(r["hdop"]) for r in good if r["hdop"]]
    return dict(trial=path.stem, gga=len(gga), valid_gga=len(good), active_rmc=len(rmc),
                first_signal_s=tracked[0]["seconds"] if tracked else "",
                first_gga_s=good[0]["seconds"] if good else "",
                first_3d_s=threed[0]["seconds"] if threed else "",
                last_fix_s=good[-1]["seconds"] if good else "",
                first_used=used[0] if used else "", median_used=median(used) if used else "",
                max_used=max(used,default=0), median_hdop=median(hdop) if hdop else "",
                peak_cn0_dbhz=max((float(r["cn0_dbhz"]) for r in tracked),default=""),
                distinct_positive_ids=len({(r["talker"],r["satellite"]) for r in tracked}))

if __name__=="__main__":
    results=[summary(Path(p)) for p in sys.argv[1:]]
    w=csv.DictWriter(sys.stdout,fieldnames=list(results[0]),lineterminator="\n")
    w.writeheader()
    w.writerows(results)

