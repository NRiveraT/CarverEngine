#!/bin/bash
# three.sh level tag "views" : eye = 1.7 m above the valley floor, foot = 1.7 m above the plain outside, 300 = the whole massif, above, near = from the ridge opposite
cd C:/carver-scratch/wt/work/mountain/land
L=../../../mountain/levels/$1.land; case $1 in Hills) p="150 14 88 5";; Canyon*) p="20 36 100 14";; *) p="200 80 72 9";; esac; set -- "$@" $p
for v in $3; do case $v in 300) c=150,95,415,18,-10;; foot) c=330,1.7,190,58,9;; eye) y=6; [ -f $L ] && y=$(python ground.py $L $4 $5 1.7); c=$4,$y,$5,$6,$7;; above) c=0,420,300,0,-55;; near) c=60,62,150,20,-6;; high) c=60,130,150,20,-22;; esac; for k in 1 2 3; do bash shot.sh $1 $2_$v $c > shot_$2.txt; head -1 shot_$2.txt; grep -q "exit 0" shot_$2.txt && break; done; done
