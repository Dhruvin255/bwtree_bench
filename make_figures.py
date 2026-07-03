#!/usr/bin/env python3
# make_figures.py — generate all figures from results*.csv WITHOUT Jupyter.
#   python3 make_figures.py
import pandas as pd, numpy as np, os
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt

os.makedirs("figures", exist_ok=True)
plt.rcParams.update({"figure.dpi":150,"savefig.dpi":150,"font.size":11,
                     "axes.grid":True,"grid.alpha":0.3,"axes.axisbelow":True})
BW="#e8590c"; SM="#2f9e44"
COLORS={"bwtree":BW,"shardedmap":"#9c36b5","sharedmap":"#1971c2","mutexmap":"#868e96","stdmap":SM}
LABEL={"bwtree":"Bw-tree (latch-free)","shardedmap":"sharded shared_mutex (64)",
       "sharedmap":"std::map + shared_mutex","mutexmap":"std::map + mutex","stdmap":"std::map (1-thread ref)"}
WL={"C":"Read-only (C)","B":"Read 95/5 (B)","A":"Balanced 50/50 (A)","W":"Write 5/95 (W)"}
ORDER=["bwtree","shardedmap","sharedmap","mutexmap","stdmap"]
CONC=["bwtree","shardedmap","sharedmap","mutexmap"]

df=pd.read_csv("results.csv")
present=[s for s in CONC if s in df.structure.unique()]
g=(df.groupby(["structure","workload","dist","threads"],as_index=False)
     .agg(thr=("throughput_mops","mean"),thr_sd=("throughput_mops","std"),
          p50=("p50_us","mean"),p99=("p99_us","mean")))
if "p999_us" in df.columns:
    g99=df.groupby(["structure","workload","dist","threads"],as_index=False).agg(p999=("p999_us","mean"))
    g=g.merge(g99,on=["structure","workload","dist","threads"],how="left")
THREADS=sorted(df.threads.unique()); TMAX=max(THREADS)

def bars_by_workload(threads,fname,title,structs):
    sub=g[(g.threads==threads)&(g.dist=="uniform")]; wls=["C","B","A","W"]
    structs=[s for s in structs if s in sub.structure.unique()]
    if not structs: return
    x=np.arange(len(wls)); w=0.8/len(structs); fig,ax=plt.subplots(figsize=(8.5,4.5))
    for i,st in enumerate(structs):
        ax.bar(x+i*w-0.4+w/2,[sub[(sub.structure==st)&(sub.workload==k)].thr.mean() for k in wls],w,label=LABEL[st],color=COLORS[st])
    ax.set_xticks(x); ax.set_xticklabels([WL[k] for k in wls],rotation=12)
    ax.set_ylabel("Throughput (Mops/s)"); ax.set_title(title); ax.legend(fontsize=8)
    fig.tight_layout(); fig.savefig(f"figures/{fname}"); plt.close(fig)

def thr_vs_threads(workload,dist,fname,title):
    sub=g[(g.workload==workload)&(g.dist==dist)]; fig,ax=plt.subplots(figsize=(7.8,4.5))
    for st in present:
        d=sub[sub.structure==st].sort_values("threads")
        if not d.empty: ax.errorbar(d.threads,d.thr,yerr=d.thr_sd.fillna(0),marker="o",capsize=3,label=LABEL[st],color=COLORS[st],lw=2)
    ax.set_xscale("log",base=2); ax.set_xticks(THREADS); ax.set_xticklabels(THREADS)
    ax.set_xlabel("threads"); ax.set_ylabel("Throughput (Mops/s)"); ax.set_title(title); ax.legend(fontsize=8)
    fig.tight_layout(); fig.savefig(f"figures/{fname}"); plt.close(fig)

bars_by_workload(1,"fig1_single_thread.png","Single-thread throughput by workload (uniform)",ORDER)
thr_vs_threads("A","uniform","fig2_threads_A_uniform.png","Throughput vs threads - balanced 50/50, uniform")
thr_vs_threads("W","uniform","fig3_threads_W_uniform.png","Throughput vs threads - write-heavy 5/95, uniform")
thr_vs_threads("C","uniform","fig3b_threads_C_uniform.png","Throughput vs threads - read-only, uniform")
bars_by_workload(TMAX,"fig4_workload_sweep.png",f"Throughput by workload at {TMAX} threads (uniform)",CONC)

# skew uniform vs zipf
sub=g[(g.workload=="A")&(g.threads==TMAX)]; structs=[s for s in CONC if s in sub.structure.unique()]
x=np.arange(len(structs)); w=0.35; fig,ax=plt.subplots(figsize=(8,4.5))
for j,dn in enumerate(["uniform","zipf"]):
    ax.bar(x+j*w-w/2,[sub[(sub.structure==st)&(sub.dist==dn)].thr.mean() for st in structs],w,label=("Uniform" if dn=="uniform" else "Zipfian"))
ax.set_xticks(x); ax.set_xticklabels([LABEL[s] for s in structs],rotation=10,fontsize=8)
ax.set_ylabel("Throughput (Mops/s)"); ax.set_title(f"Uniform vs Zipfian - balanced, {TMAX} threads"); ax.legend(fontsize=9)
fig.tight_layout(); fig.savefig("figures/fig5_skew.png"); plt.close(fig)

# p99 + p99.9 tail vs threads
sub=g[(g.workload=="A")&(g.dist=="uniform")]; fig,ax=plt.subplots(figsize=(7.8,4.5))
for st in present:
    d=sub[sub.structure==st].sort_values("threads")
    if d.empty: continue
    ax.plot(d.threads,d.p99,marker="s",label=LABEL[st]+" p99",color=COLORS[st],lw=2)
    if "p999" in d.columns: ax.plot(d.threads,d.p999,marker="^",ls="--",color=COLORS[st],lw=1.2,alpha=0.8)
ax.set_xscale("log",base=2); ax.set_yscale("log"); ax.set_xticks(THREADS); ax.set_xticklabels(THREADS)
ax.set_xlabel("threads"); ax.set_ylabel("latency (us, log)")
ax.set_title("Tail latency vs threads - balanced (solid=p99, dashed=p99.9)"); ax.legend(fontsize=7,ncol=2)
fig.tight_layout(); fig.savefig("figures/fig6_p99.png"); plt.close(fig)

# ---- Group 2 design-validation (extra/*.csv) ----
try:
    ts=pd.read_csv("extra/threshold_sweep.csv")
    fig,(a1,a2)=plt.subplots(1,2,figsize=(11,4.2))
    a1.plot(ts.threshold,ts.thr_mops,marker="o",color=BW,lw=2)
    pk=ts.loc[ts.thr_mops.idxmax()]; a1.scatter([pk.threshold],[pk.thr_mops],s=140,facecolors="none",edgecolors="black",zorder=5)
    a1.annotate(f"peak @ {int(pk.threshold)}",(pk.threshold,pk.thr_mops),textcoords="offset points",xytext=(8,-14))
    a1.set_xscale("log",base=2); a1.set_xticks(ts.threshold); a1.set_xticklabels(ts.threshold.astype(int))
    a1.set_xlabel("consolidation threshold"); a1.set_ylabel("Throughput (Mops/s)"); a1.set_title("Throughput vs threshold (50/50)")
    a2.plot(ts.threshold,ts.avg_chain_len,marker="s",color="#5f3dc4",lw=2)
    a2.set_xscale("log",base=2); a2.set_xticks(ts.threshold); a2.set_xticklabels(ts.threshold.astype(int))
    a2.set_xlabel("consolidation threshold"); a2.set_ylabel("avg delta-chain length"); a2.set_title("Delta-chain length vs threshold")
    fig.tight_layout(); fig.savefig("figures/fig7_threshold.png"); plt.close(fig)
    ss=pd.read_csv("extra/size_scaling.csv").rename(columns={"keys":"nkeys"})
    bw=ss[ss.structure=="bwtree"].sort_values("nkeys"); sm=ss[ss.structure=="stdmap"].sort_values("nkeys")
    fig,ax=plt.subplots(figsize=(7.5,4.3))
    ax.plot(bw.nkeys,bw.thr_mops,marker="o",color=BW,lw=2,label="Bw-tree"); ax.plot(sm.nkeys,sm.thr_mops,marker="o",color=SM,lw=2,label="std::map")
    ax.set_xscale("log"); ax.set_xlabel("keys in index"); ax.set_ylabel("Throughput (Mops/s)"); ax.set_title("Throughput vs index size"); ax.legend()
    fig.tight_layout(); fig.savefig("figures/fig8_size_throughput.png"); plt.close(fig)
    fig,ax=plt.subplots(figsize=(7.5,4.3))
    ax.plot(bw.nkeys,bw.bytes_per_key,marker="o",color=BW,lw=2,label="Bw-tree"); ax.plot(sm.nkeys,sm.bytes_per_key,marker="o",color=SM,lw=2,label="std::map")
    ax.set_xscale("log"); ax.set_xlabel("keys in index"); ax.set_ylabel("bytes per key"); ax.set_title("Memory footprint vs index size"); ax.legend()
    fig.tight_layout(); fig.savefig("figures/fig9_memory.png"); plt.close(fig)
    print("design figures 7,8,9 written")
except FileNotFoundError:
    print("extra/*.csv not found - run extra_experiments.sh for figs 7-9")

# ---- Fig 10: write-ratio sweep ----
try:
    wr=pd.read_csv("results_writeratio.csv")
    wr["write_pct"]=100*(1-wr.workload.str.replace("r","").astype(int)/100)
    th=sorted(wr.threads.unique())[-1]  # highest thread count present
    sub=wr[(wr.threads==th)&(wr.dist=="uniform")]
    gg=sub.groupby(["structure","write_pct"],as_index=False).throughput_mops.mean()
    fig,ax=plt.subplots(figsize=(7.8,4.5))
    for st in [s for s in CONC if s in gg.structure.unique()]:
        d=gg[gg.structure==st].sort_values("write_pct")
        ax.plot(d.write_pct,d.throughput_mops,marker="o",label=LABEL[st],color=COLORS[st],lw=2)
    ax.set_xlabel("write fraction (%)"); ax.set_ylabel("Throughput (Mops/s)")
    ax.set_title(f"Throughput vs write fraction ({th} threads, uniform)"); ax.legend(fontsize=8)
    fig.tight_layout(); fig.savefig("figures/fig10_write_ratio.png"); plt.close(fig)
    print("fig10 write-ratio written")
except FileNotFoundError:
    print("results_writeratio.csv not found - run overnight.sh for fig10")

# ---- Fig 11: skew (theta) sweep ----
try:
    sk=pd.read_csv("results_skew.csv")
    th=sorted(sk.threads.unique())[-1]
    sub=sk[sk.threads==th]
    gg=sub.groupby(["structure","theta"],as_index=False).throughput_mops.mean()
    fig,ax=plt.subplots(figsize=(7.8,4.5))
    for st in [s for s in CONC if s in gg.structure.unique()]:
        d=gg[gg.structure==st].sort_values("theta")
        ax.plot(d.theta,d.throughput_mops,marker="o",label=LABEL[st],color=COLORS[st],lw=2)
    ax.set_xlabel("Zipfian theta (higher = more skew)"); ax.set_ylabel("Throughput (Mops/s)")
    ax.set_title(f"Throughput vs access skew ({th} threads, 50/50)"); ax.legend(fontsize=8)
    fig.tight_layout(); fig.savefig("figures/fig11_skew_theta.png"); plt.close(fig)
    print("fig11 skew-theta written")
except FileNotFoundError:
    print("results_skew.csv not found - run overnight.sh for fig11")

print("done. figures in figures/")
