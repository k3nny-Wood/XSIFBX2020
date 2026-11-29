"""Runs a VBScript test in xsibatch with an empty user folder and the add-on built here, and prints what it reports.
    python tools/xsitest.py test/roundtrip.vbs
The script reports with Say "text"; a line starting with FAIL makes the run fail."""
import os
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
out = os.path.join(work, 'result.txt')
head = '''Set vkFs = CreateObject("Scripting.FileSystemObject")
Set vkOut = vkFs.CreateTextFile("%s", True)
Sub Say(vkText)
    vkOut.WriteLine vkText
End Sub
''' % out
script = os.path.join(work, 'test.vbs')
with open(sys.argv[1]) as f:
    body = f.read().replace('@FILE@', os.path.join(work, 'test.fbx'))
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
shutil.rmtree(work, ignore_errors=True)
print('test OK' if ok else 'test FAILED')
sys.exit(0 if ok else 1)
