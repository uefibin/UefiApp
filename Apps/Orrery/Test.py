"""Boot the actual release EFI, send keyboard events and capture the VGA output."""
import subprocess, os, json, time, pathlib, sys
from PIL import Image
os.chdir(pathlib.Path(__file__).resolve().parent)
exe=os.getenv("QEMU_EXE","qemu-system-x86_64.exe")
import shutil
boot=pathlib.Path("esp/EFI/BOOT")
boot.mkdir(parents=True,exist_ok=True)
shutil.copyfile("Bin/X64/Orrery.efi",boot/"BOOTX64.EFI")
out=pathlib.Path("captures")
out.mkdir(exist_ok=True)
vm=subprocess.Popen([exe,"-machine","q35","-accel","tcg","-m","256","-vga","std","-nic","none",
    "-bios",r"..\..\..\..\Build\OvmfX64\DEBUG_CLANGPDB\FV\OVMF.fd",
    "-drive","format=raw,file=fat:ro:esp,readonly=on,if=virtio","-no-reboot",
    "-display","none","-qmp","stdio"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,
    text=True,creationflags=subprocess.CREATE_NO_WINDOW)
def q(op,**args):
    print(json.dumps(dict(execute=op,arguments=args)),file=vm.stdin,flush=True)
    while True:
        line=vm.stdout.readline()
        if not line: raise RuntimeError("QEMU stopped")
        msg=json.loads(line)
        if 'return' in msg: return msg["return"]
        if 'error' in msg: raise RuntimeError(msg)
def record():
    fps=60
    encoder=subprocess.Popen(["ffmpeg","-loglevel","error","-y","-f","image2pipe",
        "-framerate",str(fps),"-vcodec","ppm","-i","-","-c:v","libx264",
        "-preset","ultrafast","-crf","16","-pix_fmt","yuv420p","-movflags","+faststart",
        str(out/"Smooth.mp4")],stdin=subprocess.PIPE,creationflags=subprocess.CREATE_NO_WINDOW)
    path=out/"record.ppm"
    try:
        key("r")
        start=time.perf_counter()
        for i in range(8*fps):
            time.sleep(max(0,start+i/fps-time.perf_counter()))
            q("screendump",filename=str(path))
            encoder.stdin.write(path.read_bytes())
        print("Recording elapsed", time.perf_counter()-start)
    finally:
        encoder.stdin.close()
        if encoder.wait(): raise RuntimeError("ffmpeg")
        path.unlink(missing_ok=True)
def key(k):
    err=q("human-monitor-command",**{'command-line':'sendkey '+k})
    if err: raise RuntimeError(err)
    time.sleep(.35)
def snap(name):
    path=out/(name+".ppm")
    q("screendump",filename=str(path))
    with Image.open(path) as im:
        im.save(path.with_suffix(".png"))
        print(name,im.size,im.getpixel((im.width//2,im.height//2)),flush=True)
    path.unlink()
try:
    print(vm.stdout.readline(),flush=True)
    q("qmp_capabilities")
    for i in range(30):
        time.sleep(1)
        path=out/"boot.ppm"
        q("screendump",filename=str(path))
        with Image.open(path) as im:
            if im.getpixel((im.width//2,im.height//2))[0]>240 and im.size==(1280,720):
                break
        if i in (6,15): snap("boot"+str(i))
    path.unlink()
    if "--record" in sys.argv:
        record()
        raise SystemExit
    time.sleep(1.6)
    snap("system")
    key("2")
    time.sleep(1.3)
    snap("earth")
    key("3")
    time.sleep(1.3)
    snap("saturn")
    key("spc")
    snap("pause")
    time.sleep(.7)
    snap("paused")
    assert (out/"pause.png").read_bytes()==(out/"paused.png").read_bytes(), "pause"
    key("r")
    key("h")
    snap("clean")
    key("spc")
    key("h")
    key("equal")
    key("o")
    time.sleep(1.3)
    snap("fast")
    assert (out/"fast.png").read_bytes()!=(out/"clean.png").read_bytes()
    key("1")
    snap("mars")
    key("4")
    snap("neptune")
    key("esc")
    time.sleep(.7)
    snap("exit")
    assert Image.open(out/"exit.png").size!=(1280,720)
    print("PASS: paused frames identical, exit restored the firmware display")
finally:
    if vm.poll() is None:
        q("quit")
        vm.wait(timeout=5)


