#!/usr/bin/env python3
"""Disposable, no-capability Windows AppContainer packaged regression.

This creates and deletes a per-run AppContainer identity; grants its SID access
only to a new temporary package/profile; and never changes firewall rules.
Use: python Tools/offline_appcontainer.py PACKAGE --output NEW_DIRECTORY
"""
import argparse, ctypes, ctypes.wintypes as w, http.server, json, msvcrt
import os, pathlib, shutil, socket, subprocess, sys, tempfile, threading, time, uuid
import verify_package as v

kernel = ctypes.WinDLL('kernel32', use_last_error=True)
userenv = ctypes.WinDLL('userenv', use_last_error=True)
advapi = ctypes.WinDLL('advapi32', use_last_error=True)
class STARTUPINFO(ctypes.Structure):
    _fields_ = [('cb',w.DWORD),('lpReserved',w.LPWSTR),('lpDesktop',w.LPWSTR),('lpTitle',w.LPWSTR),('dwX',w.DWORD),('dwY',w.DWORD),('dwXSize',w.DWORD),('dwYSize',w.DWORD),('dwXCountChars',w.DWORD),('dwYCountChars',w.DWORD),('dwFillAttribute',w.DWORD),('dwFlags',w.DWORD),('wShowWindow',w.WORD),('cbReserved2',w.WORD),('lpReserved2',ctypes.POINTER(ctypes.c_byte)),('hStdInput',w.HANDLE),('hStdOutput',w.HANDLE),('hStdError',w.HANDLE)]
class STARTUPINFOEX(ctypes.Structure):
    _fields_ = [('StartupInfo', STARTUPINFO), ('lpAttributeList',ctypes.c_void_p)]
class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [('hProcess',w.HANDLE),('hThread',w.HANDLE),('dwProcessId',w.DWORD),('dwThreadId',w.DWORD)]
class SECURITY_CAPABILITIES(ctypes.Structure):
    _fields_ = [('AppContainerSid',ctypes.c_void_p),('Capabilities',ctypes.c_void_p),('CapabilityCount',w.DWORD),('Reserved',w.DWORD)]
userenv.CreateAppContainerProfile.argtypes = [w.LPCWSTR,w.LPCWSTR,w.LPCWSTR,ctypes.c_void_p,w.DWORD,ctypes.POINTER(ctypes.c_void_p)]
userenv.CreateAppContainerProfile.restype = ctypes.c_long
userenv.DeleteAppContainerProfile.argtypes = [w.LPCWSTR]
userenv.DeleteAppContainerProfile.restype = ctypes.c_long
advapi.ConvertSidToStringSidW.argtypes = [ctypes.c_void_p,ctypes.POINTER(w.LPWSTR)]
advapi.ConvertSidToStringSidW.restype = w.BOOL
advapi.OpenProcessToken.argtypes=[w.HANDLE,w.DWORD,ctypes.POINTER(w.HANDLE)]; advapi.OpenProcessToken.restype=w.BOOL
advapi.GetTokenInformation.argtypes=[w.HANDLE,ctypes.c_int,ctypes.c_void_p,w.DWORD,ctypes.POINTER(w.DWORD)]; advapi.GetTokenInformation.restype=w.BOOL
kernel.InitializeProcThreadAttributeList.argtypes=[ctypes.c_void_p,w.DWORD,w.DWORD,ctypes.POINTER(ctypes.c_size_t)]
kernel.InitializeProcThreadAttributeList.restype=w.BOOL
kernel.UpdateProcThreadAttribute.argtypes=[ctypes.c_void_p,w.DWORD,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_void_p]
kernel.UpdateProcThreadAttribute.restype=w.BOOL
kernel.DeleteProcThreadAttributeList.argtypes=[ctypes.c_void_p]
kernel.CreateProcessW.argtypes=[w.LPCWSTR,w.LPWSTR,ctypes.c_void_p,ctypes.c_void_p,w.BOOL,w.DWORD,ctypes.c_void_p,w.LPCWSTR,ctypes.POINTER(STARTUPINFO),ctypes.POINTER(PROCESS_INFORMATION)]
kernel.CreateProcessW.restype=w.BOOL
kernel.WaitForSingleObject.argtypes=[w.HANDLE,w.DWORD]; kernel.WaitForSingleObject.restype=w.DWORD
kernel.GetExitCodeProcess.argtypes=[w.HANDLE,ctypes.POINTER(w.DWORD)]; kernel.GetExitCodeProcess.restype=w.BOOL
kernel.TerminateProcess.argtypes=[w.HANDLE,w.UINT]; kernel.CloseHandle.argtypes=[w.HANDLE]
kernel.ResumeThread.argtypes=[w.HANDLE]; kernel.ResumeThread.restype=w.DWORD
kernel.LocalFree.argtypes=[ctypes.c_void_p]

def wincheck(ok, operation):
    if not ok: raise ctypes.WinError(ctypes.get_last_error(), operation)

def sid_text(sid):
    text=w.LPWSTR(); wincheck(advapi.ConvertSidToStringSidW(sid,ctypes.byref(text)), 'ConvertSidToStringSidW')
    try: return text.value
    finally: kernel.LocalFree(ctypes.cast(text,ctypes.c_void_p))

def inspect_token(process):
    token=w.HANDLE(); wincheck(advapi.OpenProcessToken(process,0x0008,ctypes.byref(token)), 'OpenProcessToken')
    try:
        values=[]
        for kind in (29,30):
            size=w.DWORD(); advapi.GetTokenInformation(token,kind,None,0,ctypes.byref(size))
            if not size.value: raise ctypes.WinError(ctypes.get_last_error())
            buf=ctypes.create_string_buffer(size.value)
            wincheck(advapi.GetTokenInformation(token,kind,buf,size,ctypes.byref(size)), 'GetTokenInformation')
            values.append(ctypes.cast(buf,ctypes.POINTER(w.DWORD)).contents.value)
        return {'is_appcontainer':bool(values[0]),'capability_count':values[1]}
    finally: kernel.CloseHandle(token)

def app_launch(args,cwd,sid,stdout,stderr,timeout):
    size=ctypes.c_size_t()
    kernel.InitializeProcThreadAttributeList(None,1,0,ctypes.byref(size))
    buf=ctypes.create_string_buffer(size.value); attr=ctypes.cast(buf,ctypes.c_void_p)
    wincheck(kernel.InitializeProcThreadAttributeList(attr,1,0,ctypes.byref(size)), 'InitializeProcThreadAttributeList')
    cap=SECURITY_CAPABILITIES(sid,None,0,0)
    try:
        wincheck(kernel.UpdateProcThreadAttribute(attr,0,0x00020009,ctypes.byref(cap),ctypes.sizeof(cap),None,None), 'UpdateProcThreadAttribute')
        with open(os.devnull,'rb') as inp, open(stdout,'wb') as out, open(stderr,'wb') as err:
            handles=[msvcrt.get_osfhandle(f.fileno()) for f in (inp,out,err)]
            for h in handles: os.set_handle_inheritable(h,True)
            si=STARTUPINFOEX(); si.StartupInfo.cb=ctypes.sizeof(si); si.lpAttributeList=attr
            si.StartupInfo.dwFlags=0x100; si.StartupInfo.hStdInput,si.StartupInfo.hStdOutput,si.StartupInfo.hStdError=handles
            pi=PROCESS_INFORMATION(); cmd=ctypes.create_unicode_buffer(subprocess.list2cmdline([str(x) for x in args]))
            start=time.monotonic()
            try:
                wincheck(kernel.CreateProcessW(str(args[0]),cmd,None,None,True,0x00080000|0x08000000|0x00000004,None,str(cwd),ctypes.byref(si.StartupInfo),ctypes.byref(pi)), 'CreateProcessW')
            finally:
                for h in handles: os.set_handle_inheritable(h,False)
            try:
                try: token_info=inspect_token(pi.hProcess)
                except Exception:
                    kernel.TerminateProcess(pi.hProcess,1)
                    raise
                if kernel.ResumeThread(pi.hThread)==0xffffffff:
                    kernel.TerminateProcess(pi.hProcess,1)
                    raise ctypes.WinError(ctypes.get_last_error())
                wait=kernel.WaitForSingleObject(pi.hProcess,round(timeout*1000))
                timed_out=wait==258
                if timed_out: kernel.TerminateProcess(pi.hProcess,124); kernel.WaitForSingleObject(pi.hProcess,5000)
                elif wait!=0: raise OSError('WaitForSingleObject returned '+str(wait))
                code=w.DWORD(); wincheck(kernel.GetExitCodeProcess(pi.hProcess,ctypes.byref(code)), 'GetExitCodeProcess')
                return {'pid':pi.dwProcessId,'exit_code':None if timed_out else code.value,'timed_out':timed_out,'elapsed_seconds':round(time.monotonic()-start,3),'args':[str(x) for x in args], 'token':token_info}
            finally: kernel.CloseHandle(pi.hThread); kernel.CloseHandle(pi.hProcess)
    finally: kernel.DeleteProcThreadAttributeList(attr)

class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.seen.append(self.path)
        self.send_response(200); self.end_headers(); self.wfile.write(b'control-ok')
    def log_message(self,*args): pass

def run(package,output,timeout):
    output.mkdir(parents=True,exist_ok=False)
    result={'schema':1,'method':'AppContainer with SECURITY_CAPABILITIES CapabilityCount=0','machine_wide_firewall_changes':False,'errors':[], 'runs':[], 'retail_build':'steam:19115871','reference_hashes':{str(k.relative_to(v.ROOT)):x for k,x in v.PINS.items()}}
    result['errors'].extend(v.check_pin())
    name='NovaOblivionOffline.'+uuid.uuid4().hex
    sid=ctypes.c_void_p(); hr=userenv.CreateAppContainerProfile(name,name,'Disposable isolated game regression',None,0,ctypes.byref(sid))
    if hr != 0: raise OSError(f'CreateAppContainerProfile HRESULT 0x{hr & 0xffffffff:08x}')
    result['appcontainer_name']=name
    try:
      result['sid']=sid_text(sid)
      with tempfile.TemporaryDirectory(prefix='oblivion-no-network-') as t:
        temp=pathlib.Path(t); relocated=temp/'relocated'/'Windows'; shutil.copytree(package,relocated)
        result['package_files']=v.inventory(package)
        if v.inventory(relocated)!=result['package_files']: raise ValueError('copied package hash mismatch')
        # Grant access to the disposable tree only. No system/owner ACLs are changed.
        grant=subprocess.run(['icacls.exe',str(temp),'/grant',f"*{result['sid']}:(OI)(CI)M",'/T','/C','/Q'],capture_output=True,text=True,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0),timeout=120)
        if grant.returncode: raise OSError(f'icacls temporary tree failed: {grant.stderr} {grant.stdout}')
        exe_candidates=list(relocated.glob('**/Binaries/Win64/OblivionParity.exe'))+list(relocated.glob('**/Binaries/Win64/OblivionParity-Win64-Shipping.exe'))
        if len(exe_candidates)!=1: raise ValueError(f'expected one game executable, found {exe_candidates}')
        exe=exe_candidates[0]; result['executable']=exe.relative_to(relocated).as_posix()
        server=http.server.ThreadingHTTPServer(('0.0.0.0',0),Handler); server.seen=[]
        thread=threading.Thread(target=server.serve_forever,daemon=True); thread.start()
        try:
            curl=pathlib.Path(os.environ['SystemRoot'])/'System32'/'curl.exe'
            addresses=[('loopback','127.0.0.1')]
            try:
                # UDP connect selects a route without sending a packet.
                with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as probe:
                    probe.connect(('192.0.2.1',9)); local_ip=probe.getsockname()[0]
                if local_ip and not local_ip.startswith('127.'): addresses.append(('local-interface',local_ip))
            except OSError: pass
            controls=[]
            for label,ip in addresses:
                base=f'http://{ip}:{server.server_port}/'
                ordinary_url=base+label+'-ordinary'; app_url=base+label+'-container'
                control=subprocess.run([str(curl),'--noproxy','*','--max-time','4','-sS',ordinary_url],capture_output=True,text=True,timeout=10,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
                so=output/f'socket-{label}.stdout'; se=output/f'socket-{label}.stderr'
                denied=app_launch([curl,'--noproxy','*','--max-time','4','-sS',app_url],temp,sid,so,se,10)
                controls.append({'label':label,'url':base,'ordinary_exit':control.returncode,'ordinary_body':control.stdout,'appcontainer':denied,'app_stdout':so.read_text(errors='replace'),'app_stderr':se.read_text(errors='replace'),'ordinary_seen':('/'+label+'-ordinary') in server.seen,'app_seen':('/'+label+'-container') in server.seen})
            result['socket_controls']=controls
        finally: server.shutdown(); server.server_close(); thread.join()
        for index in (1,2):
            out=output/f'run-{index}'; out.mkdir(); u=temp/f'user-{index}'; u.mkdir()
            e={'index':index,'userdir':str(u),'userdir_initially_empty':not any(u.iterdir())}
            for phase in ('write','read'):
                report=out/f'{phase}.json'
                args=[exe,'-nullrhi','-unattended','-nosound','-nopause',f'-UserDir={u}',f'-ParityScenario={phase}',f'-ParityReport={report}']
                # Put the report in the granted temporary tree, then archive it.
                temp_report=u/f'{phase}-receipt.json'; args[-1]=f'-ParityReport={temp_report}'
                r=app_launch(args,exe.parent,sid,out/f'{phase}.stdout.txt',out/f'{phase}.stderr.txt',timeout)
                if temp_report.exists():
                    shutil.copyfile(temp_report,report); r['receipt_sha256']=v.digest(report); r['receipt']=json.loads(report.read_text(encoding='utf-8-sig'))
                e[phase]=r
                if phase=='write':
                    e['files_after_write']=v.inventory(u)
                    for rel,h in e['files_after_write'].items():
                        if rel.lower().endswith('.sav'):
                            dest=out/'saves'/rel; dest.parent.mkdir(parents=True,exist_ok=True); shutil.copyfile(u/rel,dest)
                            if v.digest(dest)!=h: raise ValueError('save archive hash mismatch')
                else: e['files_after_read']=v.inventory(u)
            result['runs'].append(e)
    finally:
        deleted=userenv.DeleteAppContainerProfile(name); kernel.LocalFree(sid)
        result['profile_delete_hresult']=f'0x{deleted & 0xffffffff:08x}'
        if deleted!=0: result['errors'].append('failed to delete AppContainer profile')
    v.validate(result)
    all_processes=[e[phase] for e in result['runs'] for phase in ('write','read')]+[c['appcontainer'] for c in result['socket_controls']]
    token_ok=all(p['token']=={'is_appcontainer':True,'capability_count':0} for p in all_processes)
    result['checks'].append({'name':'all process tokens are AppContainer with zero capabilities','passed':token_ok,'detail':[p['token'] for p in all_processes]})
    if not token_ok: result['errors'].append('actual process token isolation check failed')
    for c in result['socket_controls']:
        socket_ok=(c['ordinary_exit']==0 and c['ordinary_body']=='control-ok' and c['ordinary_seen'] and not c['app_seen'] and c['appcontainer']['exit_code'] in (7,28) and not c['appcontainer']['timed_out'] and not c['app_stdout'] and 'connect' in c['app_stderr'].lower())
        result['checks'].append({'name':'ordinary socket succeeds; no-capability appcontainer cannot connect: '+c['label'],'passed':socket_ok,'detail':c})
        if not socket_ok: result['errors'].append('network negative control failed: '+c['label'])
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__); p.add_argument('package',type=pathlib.Path); p.add_argument('--output',required=True,type=pathlib.Path); p.add_argument('--timeout',type=float,default=120); a=p.parse_args()
    try:
        package=a.package.resolve(strict=True); output=a.output.resolve()
        if not package.is_dir() or output==package or package in output.parents or a.timeout<=0: raise ValueError('invalid package, output, or timeout')
        result=run(package,output,a.timeout)
        (output/'verification.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
        print(json.dumps({'output':str(output),'passed':not result['errors'],'errors':result['errors']},indent=2)); return 1 if result['errors'] else 0
    except Exception as exc: print(f'error: {type(exc).__name__}: {exc}',file=sys.stderr); return 2
if __name__=='__main__': sys.exit(main())
