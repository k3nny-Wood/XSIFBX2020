"""Runs a VBScript test in xsibatch with an empty user folder and the add-on built here, and prints what it reports.
    python tools/xsitest.py test/roundtrip.vbs
The script reports with Say "text"; a line starting with FAIL makes the run fail."""
import os
import struct
import zlib
import shutil
import subprocess
import sys
import tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
softimage = os.environ.get('XSI_BIN', r'C:\Program Files\Autodesk\Softimage 2015 SP2\Application\bin')
dll = os.path.join(root, os.environ.get('PLUGDIR', r'workgroup\Addons\XsiFbx\Application\Plugins'), 'XsiFbx.64.dll')

work = tempfile.mkdtemp(prefix='xsifbx_')
home = os.path.join(work, 'home')
os.makedirs(os.path.join(home, 'Application', 'Plugins'))
shutil.copy(dll, os.path.join(home, 'Application', 'Plugins'))
# materials are tested with the Sycles add-on when it is installed (linked in, and unlinked before the cleanup)
sycles = os.path.join(os.path.expanduser('~'), 'Autodesk', 'Softimage_2015_SP2', 'Addons', os.environ.get('XSI_SYCLES', 'Sycles_v2'))
link = os.path.join(home, 'Addons', os.path.basename(sycles))
if os.path.isdir(sycles) and os.environ.get('XSI_SYCLES') != '':
    os.makedirs(os.path.dirname(link), exist_ok=True)
    subprocess.run(['cmd', '/c', 'mklink', '/J', link, sycles], check=True, capture_output=True)
out = os.path.join(work, 'result.txt')
head = '''Set vkFs = CreateObject("Scripting.FileSystemObject")
Set vkOut = vkFs.CreateTextFile("%s", True)
Sub Say(vkText)
    vkOut.WriteLine vkText
End Sub
''' % out
script = os.path.join(work, 'test.vbs')


def png(name, rgb):   # a 4 x 4 picture of one colour, for tests that need picture files
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    raw = (b'\0' + bytes(rgb) * 4) * 4
    with open(os.path.join(work, name), 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 4, 4, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


for i, n in enumerate(['albedo', 'rough', 'metal', 'normal', 'opacity', 'glow', 'ao', 'height', 'gloss']):
    png(n + '.png', (40 + i * 20, 128, 255 - i * 20))
with open(sys.argv[1]) as f:
    body = f.read().replace('@FILE@', os.path.join(work, 'test.fbx')).replace('@DIR@', work)
with open(script, 'w') as f:
    f.write(head + body + '\nSay "end of script"\nvkOut.Close\n')
bat = os.path.join(work, 'run.bat')
with open(bat, 'w') as f:
    f.write('@echo off\ncall "%s\\setenv.bat"\nset XSI_USERHOME=%s\n"%s\\XSIBatch.exe" -processing -script "%s"\n' % (softimage, home, softimage, script))
try:
    r = subprocess.run(['cmd', '/c', bat], capture_output=True, text=True, errors='replace', timeout=300, cwd=work)
    log = r.stdout + r.stderr
except subprocess.TimeoutExpired:
    log = 'TIMED OUT'
result = open(out, errors='replace').read() if os.path.exists(out) else ''
print(result or 'the script never ran')
for line in log.split('\n'):
    if '[XsiFbx]' in line or 'ERROR :' in line and 'XsiFbx' in line:
        print('  log:', line.strip())
ok = 'end of script' in result and not any(l.startswith('FAIL') for l in result.split('\n'))
if not ok:
    print(log[-3000:])
if os.path.exists(link):
    os.rmdir(link)   # the link only: never delete through it
shutil.rmtree(work, ignore_errors=True)
print('test OK' if ok else 'test FAILED')
sys.exit(0 if ok else 1)
