#!/bin/bash
# one.sh tag x,y,z,yaw,pitch W H natural|drawn|dry [most plant triangles] : rock, ground and plants from one generation, seen from this camera
P=C:/carver-scratch; L=$P/cover/root/levels; B=$L/cl_base.carver.json; cd $P/side
export ONE=1 SUN=${SUN:-332,44} FOV=${FOV:-50} CAM=$(echo $2 | cut -d, -f1-3); o=one; rock=blocks
if [ $5 = dry ]; then o=dry; rock=slabs; export LAND=dry CLIFF='{"baseColor":{"rgb":[1.05,0.78,0.62]}}' SOIL='[0.80,0.55,0.36]' SOILMAT='Packed sand' MOSS='[1.0,1.0,1.0]'; fi
mkdir -p $o/assets/imported pics
./side.exe $L/cl_drawn.carver.json $B 18 $rock $o ${SEED:-7} | head -1; ./one.exe $B $o/solids_$rock.bin $o $rock | head -1
if [ $5 = drawn ]; then SHARED=$o/map_$rock.bin ./top.exe $B 18 grass $o .09 .004 $o/pieces_$rock.bin | tail -1; python level.py add cl_$1 cl_base $o/side_$rock.json test-cliff $o/cover_18_grass.json test-grass
else ./plants.exe $B $o/solids_$rock.bin $o/surface_$rock.bin $o $1 $2 $3 $4 ${6:-160000}; python level.py one cl_$1 cl_base $o/side_$rock.json $o/one_$rock.json $o/plants_$1.json; fi
bash pic.sh $1 cl_$1 $2 $3x$4
