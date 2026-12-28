#!/bin/bash
# batch.sh level tag view ... : several pictures one after the other
cd C:/carver-scratch/wt/work/mountain/land
while [ $# -ge 3 ]; do bash three.sh $1 $2 "$3"; shift 3; done; date
