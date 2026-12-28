# SPDX-License-Identifier: GPL-3.0-or-later
"""Contact sheet of a finished character: front, side, face and a bent pose. Runs inside Blender; make.py --sheet starts it for you.

  blender -b -t 4 -P sheet.py -- character.glb out.png

The poses use bone names of the game_engine rig.
"""
import os,sys,tempfile
sys.dont_write_bytecode=True                # keeps __pycache__ out of the project
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from stage import load,stage,box,shoot,bend,join
glb,out=sys.argv[sys.argv.index('--')+1:][:2];rig,meshes=load(glb)
if 'head' not in rig.pose.bones: print('REFUSED: The contact sheet needs a character with the game_engine rig');sys.exit(1)
stage(640,1000);h=box(meshes)[1].z;z=(rig.matrix_world@rig.pose.bones['head'].head).z
with tempfile.TemporaryDirectory(prefix='sheet_',ignore_cleanup_errors=True) as t:
    def go(n,eye,look,lens): return shoot(f'{t}/{n}.png',eye,look,lens)
    im=[go('front',(0,-4.6,h*.55),(0,0,h*.5),62),go('side',(4.6,-.3,h*.55),(0,0,h*.5),62),go('face',(.12,-.95,z+.09),(0,0,z+.055),72)]
    bend(rig);im.append(go('bent',(1.9,-4.2,h*.6),(0,-.05,h*.52),58))
    join(im,out)
print('SHEET',out)
