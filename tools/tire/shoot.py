"""GARAGE=folder shoot.py RESOURCES PREFIX OUT.png [key=value...] : uses the staging of Garage/src/preview.py on a copy of a pack."""
import sys,os,json,tempfile,subprocess,shutil
from pathlib import Path
G=Path(os.environ['GARAGE']); sys.path.insert(0,str(G/'src')); sys.dont_write_bytecode=True
res,prefix,out=Path(sys.argv[1]),sys.argv[2],Path(sys.argv[3]).resolve()
import preview
opt=dict(fov=22.0,pitch=34.5,distance=14.0,at=[0,.45,0],yaw=0.0,scale=2); opt.update({k:json.loads(v) for k,v in (a.split('=') for a in sys.argv[4:])})
with tempfile.TemporaryDirectory(prefix='tire-') as t:
    car=Path(t)/'pack'; t=Path(t)/'stage'; t.mkdir(); shutil.copytree(res,car)
    scene=car/'Ego/3/Model_3.tscn'; text=scene.read_text() # the weather around the car stays out of the picture
    for line in [l for l in text.splitlines(True) if '/Weather/Weather.tscn"' in l or '[node name="MissionWeather"' in l]: text=text.replace(line,'')
    scene.write_text(text); res=car
    fix='MissionS' in prefix; preview.slug=prefix.split('/')[1]
    preview.stage(t,res,fix,out.parent,False,0.0)
    shutil.copy2(Path(__file__).with_name('tire.gd'),t/'tire.gd')
    w,h=600*opt['scale'],500*opt['scale']
    pg=(t/'project.godot').read_text().replace('width=960',f'width={w}').replace('height=600',f'height={h}').replace('[rendering]','window/per_pixel_transparency/allowed=true\nwindow/per_pixel_transparency/enabled=true\n[rendering]')
    (t/'project.godot').write_text(pg)
    (t/'config.json').write_text(json.dumps(dict(opt,prefix='res://'+prefix,out=str(out))))
    r=subprocess.run([str(preview.GODOT),'--path',str(t),'--video-driver','GLES2','--audio-driver','Dummy','--resolution',f'{w}x{h}','--no-window','-s','tire.gd'],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=60)
    'TIRE_OK' in r.stdout or print(r.stdout[-1500:]); sys.exit(0 if 'TIRE_OK' in r.stdout else 1)
