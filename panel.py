"""Opt-in local Wi-Fi Button controls. No service, downloads or permanent port."""
from collections import deque
from datetime import date
from heapq import nlargest
from pathlib import Path
import base64
import ipaddress
import json
import math
import os
import re
import runpy
import secrets
import select
import signal
import socket
import struct
import subprocess
import time

BASE = Path(__file__).resolve().parent
labels = runpy.run_path(str(BASE / 'labels.py'))
atomic, labelled, prediction = (labels[k] for k in ('atomic', 'labelled', 'prediction'))
Review = labels['Review']
CLOCK = time.monotonic
IDLE, LOST = 600, 30
REVIEW_LIMIT = 10
WB_PRESS, WB_RESET, WB_FILTERED = 6, 8, 10  # wifi_button.h, on both sample streams


def link(interface):
    addresses = json.loads(subprocess.check_output(
        ['ip', '-j', '-4', 'addr', 'show', 'dev', interface], timeout=4))
    private = [ipaddress.ip_network(n) for n in ('10.0.0.0/8','192.168.0.0/16','172.16.0.0/12')]
    for device in addresses:
        for a in device['addr_info']:
            addr = ipaddress.ip_interface(f"{a['local']}/{a['prefixlen']}")
            if any(addr.network.subnet_of(n) for n in private):
                return addr
    raise ValueError(f'No private IPv4 address on {interface}. Connect to the home Wi-Fi first.')


def qr_png(url):
    """Use libqrencode if already installed. No session key leaves this LAN."""
    import ctypes as c
    import zlib
    class QR(c.Structure):
        _fields_ = [('version',c.c_int), ('width',c.c_int), ('cells',c.POINTER(c.c_ubyte))]
    try:
        lib = c.CDLL('libqrencode.so.4')
    except OSError:
        return ''
    lib.QRcode_encodeString8bit.restype = c.POINTER(QR)
    lib.QRcode_encodeString8bit.argtypes = [c.c_char_p,c.c_int,c.c_int]
    lib.QRcode_free.argtypes = [c.POINTER(QR)]
    lib.QRcode_free.restype = None
    ptr = lib.QRcode_encodeString8bit(url.encode('ascii'), 0, 1)
    if not ptr:
        return ''
    try:
        size = ptr.contents.width
        cells = bytes(ptr.contents.cells[:size*size])
    finally:
        lib.QRcode_free(ptr)
    def chunk(tag, data):
        block = tag + data
        return struct.pack('>I',len(data)) + block + struct.pack('>I',zlib.crc32(block))
    scale = 6
    w = (size + 8) * scale
    raw = bytearray()
    for y in range(-4,size+4):
        row = b'\0' + b''.join((b'\0' if 0<=x<size and 0<=y<size and cells[y*size+x]&1
                                else b'\xff') * scale for x in range(-4,size+4))
        raw.extend(row * scale)
    png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR',struct.pack('>IIBBBBB',w,w,8,0,0,0,0))
           + chunk(b'IDAT',zlib.compress(raw)) + chunk(b'IEND',b''))
    return base64.b64encode(png).decode('ascii')


def frontend(addr, channel):
    """Unprivileged HTTP process. Only fixed assets and one bounded JSON endpoint."""
    import http.server
    import socketserver
    import threading
    import hmac
    import sys
    assets = {path:(mime, (BASE/name).read_bytes()) for path,mime,name in (
        ('/','text/html; charset=utf-8','panel.html'),
        ('/panel.css','text/css; charset=utf-8','panel.css'),
        ('/panel.js','text/javascript; charset=utf-8','panel.js'))}
    # Share the project artwork offline. Packaged installations can flatten
    # these files next to panel.py. No request path is used to open a file.
    art = BASE/'docs'/'assets'
    for name,mime in (
            ('button.svg','image/svg+xml'), ('hand/00.webp','image/webp'),
            ('fonts/inter-tight-normal.woff2','font/woff2'),
            ('fonts/inter-tight-italic.woff2','font/woff2'),
            ('fonts/plex-mono.woff2','font/woff2'),
            ('fonts/Inter-Tight-OFL.txt','text/plain; charset=utf-8'),
            ('fonts/IBM-Plex-Mono-OFL.txt','text/plain; charset=utf-8')):
        file = art/name if art.is_dir() else BASE/('panel-'+Path(name).name)
        assets['/assets/'+name] = (mime, file.read_bytes())
    token = secrets.token_urlsafe(24)
    auth = ('Bearer '+token).encode()
    hello = secrets.token_hex(8)
    mutex = threading.Lock()
    peers = {}
    owner=os.getppid()
    class Server(http.server.ThreadingHTTPServer):
        server_bind = socketserver.TCPServer.server_bind
        def service_actions(self):
            if os.getppid()!=owner or owner==1:
                raise SystemExit
        # A browser may pre-connect. Don't let an unused connection block polling.
        slots = threading.BoundedSemaphore(6)
        def verify_request(self, request, client):
            request.settimeout(3)
            return ipaddress.ip_address(client[0]) in addr.network
        def process_request(self, request, client):
            if self.slots.acquire(False):
                super().process_request(request,client)
            else:
                self.shutdown_request(request)
        def process_request_thread(self, request, client):
            try:
                super().process_request_thread(request,client)
            finally:
                self.slots.release()
        def handle_error(self, request, client):
            pass  # Don't echo URLs, session keys or client details to logs.

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self,*args):
            pass
        def send_error(self,code,*args):
            self.reply(code,b'')
        def reply(self,code,body,mime='text/plain'):
            self.close_connection = True
            self.send_response_only(code)
            self.send_header('Content-Type',mime)
            self.send_header('Content-Length',str(len(body)))
            self.send_header('Cache-Control','no-store')
            self.send_header('Connection','close')
            self.send_header('Referrer-Policy','no-referrer')
            self.send_header('X-Content-Type-Options','nosniff')
            self.send_header('Cross-Origin-Resource-Policy','same-origin')
            self.send_header('Content-Security-Policy',
                "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data:; "
                "font-src 'self'; connect-src 'self'; frame-ancestors 'none'; form-action 'none'; base-uri 'none'")
            self.end_headers()
            self.wfile.write(body)
        def valid_host(self):
            return len(self.headers.get_all('Host',[]))==1 and self.headers['Host'].lower() in hosts
        def do_GET(self):
            if not self.valid_host():
                return self.reply(403,b'')
            if self.path=='/hello':
                return self.reply(200,hello.encode())
            if self.path not in assets:
                return self.reply(404,b'')
            mime,body=assets[self.path]
            self.reply(200,body,mime)
        def do_POST(self):
            hdr=self.headers
            if (self.path!='/api' or not self.valid_host() or hdr.get('Origin')!='http://'+hdr['Host']
                    or hdr.get_content_type()!='application/json' or 'Transfer-Encoding' in hdr
                    or len(hdr.get_all('Content-Length',[]))!=1
                    or not hmac.compare_digest(auth,hdr.get('Authorization','').encode())):
                return self.reply(403,b'')
            n=hdr['Content-Length']
            if not re.fullmatch('[1-9][0-9]{0,3}',n) or int(n)>1024:
                return self.reply(400,b'')
            try:
                data=self.rfile.read(int(n))
                obj=json.loads(data)
                if len(data)!=int(n) or not isinstance(obj,dict):
                    raise ValueError()
                with mutex:
                    now=CLOCK()
                    for key in list(peers):
                        if now-peers[key]>12:
                            del peers[key]
                    peers[self.client_address[0]]=now
                    if obj.get('op')=='invite':
                        res={'code':qr,'name':dns,'ip':ip}
                    else:
                        channel.sendall(data)
                        res=json.loads(channel.recv(65536))
                    res['peers']=len(peers)
                    out=json.dumps(res,separators=(',',':'),allow_nan=False).encode()
            except (OSError,ValueError,TypeError,RecursionError):
                return self.reply(400,b'')
            self.reply(200,out,'application/json')

    host = socket.gethostname().split('.')[0].lower()
    if not re.fullmatch('[a-z0-9-]{1,63}', host):
        host = ''
    for port in range(8787,8797):
        try:
            httpd=Server((str(addr.ip),port), Handler, bind_and_activate=False)
            httpd.server_bind()
            httpd.server_activate()
            break
        except OSError:
            httpd.server_close()
    else:
        sys.exit('No spare panel port.')
    ip=f'{addr.ip}:{port}'
    dns=f'{host}.local:{port}' if host else ip
    hosts={dns,ip}
    qr=qr_png('http://'+ip+'/#'+token)
    print('Wi-Fi Button  ·  local calibration')
    print('Only share these temporary control links on a trusted network.')
    print('Check '+hello)
    print('Local http://'+dns+'/#'+token)
    print('Direct http://'+ip+'/#'+token)
    print('End the session in the panel or press Ctrl-C here. Idle timeout 10 minutes.',flush=True)
    httpd.serve_forever()


def serve(device, interface, *, watch_stdin=False):
    """Trusted device controller and unprivileged HTTP, connected by JSON only."""
    address=link(interface)
    one,two=socket.socketpair(socket.AF_UNIX,socket.SOCK_SEQPACKET)
    pid=os.fork()
    if pid==0:
        one.close()
        # The HTTP worker must not inherit the controller's lock, Wi-Fi interface or files.
        fd=two.fileno()
        os.closerange(3,fd)
        os.closerange(fd+1,1048576)
        with open(os.devnull,'rb') as unused:
            os.dup2(unused.fileno(),0)
        if os.getuid()==0:
            os.setgroups([])
            os.setgid(65534)
            os.setuid(65534)
        try:
            frontend(address,two)
        except KeyboardInterrupt:
            pass
        except Exception as e:
            print('Could not start the panel.',e,flush=True)
        finally:
            os._exit(0)
    two.close()
    def interrupted(*args):
        raise KeyboardInterrupt
    signal.signal(signal.SIGHUP,interrupted)
    signal.signal(signal.SIGTERM,interrupted)
    try:
        panel=Panel(device)
        one.settimeout(2)
        # A noninteractive SSH launcher keeps a pipe open for this session.
        # EOF (or unexpected input) ends it even without a terminal hangup.
        inputs=[one,0] if watch_stdin else [one]
        while True:
            readable=select.select(inputs,[],[],device.tick)[0]
            if 0 in readable:
                break
            if one in readable:
                data=one.recv(1025)
                if not data:
                    break
                try:
                    if len(data)>1024:
                        raise ValueError('Request too large.')
                    req=json.loads(data)
                    if not isinstance(req,dict):
                        raise ValueError('Invalid request.')
                    panel.update()
                    result=panel.request(req)
                except (KeyError,TypeError,RecursionError,OverflowError):
                    result={'error':'Check the selected option and try again.'}
                except (ValueError,OSError,subprocess.SubprocessError) as err:
                    result={'error':str(err)[:220]}
                one.sendall(json.dumps(result,allow_nan=False).encode())
                if panel.closed:
                    time.sleep(.15)
                    break
            panel.update()
            idle=CLOCK()-panel.last
            if panel.mode and (idle>LOST or CLOCK()>=panel.until):
                panel.finish('Connection timed out' if idle>LOST else 'Timer finished')
            if idle>IDLE:
                break
    except (KeyboardInterrupt,BrokenPipeError,ConnectionResetError):
        pass
    finally:
        one.close()
        if 'panel' in locals():
            panel.cancel()
        try:
            os.kill(pid,signal.SIGTERM)
        except ProcessLookupError:
            pass
        os.waitpid(pid,0)
        print('Calibration closed. The local port is off.')


def profile_stats(path):
    if not path.exists():
        return {'samples':0, 'dips':0}
    magic,hz,count,dips=struct.unpack_from('=8sQQd',path.read_bytes())
    if magic!=b'WFBR\2\0\0\0' or hz!=20:
        raise ValueError('This panel needs a 20 Hz room profile.')
    return {'samples':count, 'dips':int(dips)}


def need(gain):
    return 2 if gain<=1 else 4*math.ceil(2*(gain-1))


class Panel:
    def __init__(self, device):
        self.dev=device
        self.store=device.store
        self.bank=self.store.load()
        self.draft=device.data/'room-draft.model'
        self.base=device.data/'room-origin'
        self.tmp=device.data/'room-working.model'
        self.previous=device.data/'previous-room.json'
        self.trace=deque(maxlen=400)
        self.closed=False
        self.last=CLOCK()
        self.next_collect=0
        self.mode=self.message=''
        self.phase=0
        self.gaps=self.samples=self.revision=0
        self.trainer=self.proposal=None
        self.refresh()

    def refresh(self):
        self.room=profile_stats(self.dev.model)
        self.pending=profile_stats(self.draft) if self.draft.exists() else None
        self.profile=self.store.active()
        # Older labels still train and check the filter after their cards expire.
        self.checks=len(labelled(self.bank,True))
        self.training=len(labelled(self.bank))
        self.proposal=None
        self.review_day=date.today()
        today=(k for k,r in self.bank.items() if r.get('epoch') and
               date.fromtimestamp(r['epoch'])==self.review_day)
        self.order=nlargest(REVIEW_LIMIT,today,key=lambda k:self.bank[k]['epoch'])
        # Filter within the same ten so answering cannot surface an older card.
        self.queue=labels['unseen']({k:self.bank[k] for k in self.order})
        self.revision+=1

    def update(self):
        for t,db,flags,phase,event in self.dev.read():
            self.phase=phase
            self.trace.append((t,db or None,event))
            if self.mode and t>=self.start:
                self.samples+=bool(db)
                self.presses+=event==WB_PRESS
                if flags&7 or not db:
                    self.gaps+=1
                if self.trainer:
                    # An AP change or gap resets the model's sample window. A
                    # channel switch keeps calibration but cancels the gesture.
                    r=0 if flags&5 else db
                    mark=' retune' if r and (flags&2 or event==9) else ''
                    try:
                        self.trainer.stdin.write(f'{t:.6f} {r}{mark}\n'.encode())
                    except OSError:
                        self.cancel()
                        self.message='Training stopped unexpectedly. The previous profile is safe.'
        if CLOCK()>=self.next_collect:
            self.next_collect=CLOCK()+.6
            if self.dev.collect(self.bank):
                self.store.save(self.bank)
                self.refresh()

    def online(self):
        return bool(self.trace and CLOCK()-self.trace[-1][0]<1 and self.trace[-1][1])

    def state(self):
        # Keep the actual 20 Hz samples. Missing ticks appear as gaps.
        now=CLOCK()
        strip=list(self.trace)
        live=self.online()
        tail=strip[-1][0] if strip else now
        graph=[None]*400
        # A decision lasts one sample. Keep it through browser polls and
        # anchor each accepted press to the same clock as its reading.
        markers=[]
        decision=None
        for t,y,event in strip:
            p=399-round((tail-t)*20)
            if p>=0:
                graph[p]=y
                if event==WB_PRESS:
                    markers.append(p)
                if live and now-t<3:
                    if event==WB_RESET:
                        decision=None
                    elif event in (WB_PRESS, WB_FILTERED):
                        decision='press' if event==WB_PRESS else 'filtered'
        # A display-only summary of the middle 80% of plotted readings.
        # Keep missing data distinct from a genuinely flat signal.
        values=sorted(y for y in graph if y is not None)
        spread=None
        if live and len(values)>=40:
            last=len(values)-1
            spread=values[(9*last+5)//10] - values[(last+5)//10]
        rec=None
        if self.mode:
            rec=dict(mode=self.mode,sec=int(now-self.start),samples=self.samples,gaps=self.gaps,
                     events=sum(r.get('epoch',0)>=self.epoch for r in self.bank.values()),
                     presses=self.presses,limit=self.limit)
        return dict(device=self.dev.name,live=live,phase=self.phase,graph=graph,spread=spread,
                    presses=markers,decision=decision,
                    gain=self.dev.gain,room=self.room,draft=self.pending,rec=rec,
                    message=self.message,review=bool(self.profile),ai=self.dev.ai,
                    total=len(self.order),todo=len(self.queue),training=self.training,checks=self.checks,
                    canUndo=self.previous.exists(),undoLabels=self.store.backup.exists(),
                    revision=self.revision,standalone=self.dev.standalone)

    def verify_origin(self):
        if self.pending and (not self.base.exists() or self.base.read_bytes()!=self.current_model()):
            raise ValueError('The active model changed. Discard the old recording before starting a new one.')

    def current_model(self):
        return self.dev.model.read_bytes() if self.dev.model.exists() else b''

    def reserve_device(self):
        if not self.online() or self.phase not in (1,2):
            raise ValueError('Wait until the button is ready and uncovered.')
        self.dev.pause()
        try:
            # A brief dip may have started while the page was refreshing.
            # Check again under the action lock after any pending decision.
            self.update()
            if not self.online() or self.phase!=1:
                raise ValueError('The button is still busy. Wait for Ready and try again.')
        except BaseException:
            self.dev.resume()
            raise

    def record(self, mode, duration):
        if mode not in ('room','practice') or type(duration)!=int or duration not in (0,60,300,900,3600):
            raise ValueError('Choose a recording mode and duration.')
        if mode=='practice' and not self.dev.ai:
            raise ValueError('Learn a room profile first to label practice gestures.')
        self.reserve_device()
        try:
            if mode=='room':
                self.verify_origin()
                current=self.current_model()
                atomic(self.base,current)
                seed=self.draft.read_bytes() if self.pending else current
                if seed:
                    atomic(self.tmp,seed)
                else:
                    self.tmp.unlink(missing_ok=True)
                self.trainer=subprocess.Popen([str(BASE/'wifi-button'),'--train','--replay',
                    '--sensitivity','0.5','--model',str(self.tmp)],
                    stdin=subprocess.PIPE,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            self.mode=mode
            self.message=''
            self.samples=self.gaps=self.presses=0
            self.epoch=time.time()
            self.start=CLOCK()
            if self.dev.standalone:
                self.dev.start_recording(mode)
            self.limit=duration
            self.until=self.start+duration if duration else float('inf')
            self.revision+=1
        except BaseException:
            self.cancel()
            raise

    def cancel(self):
        self.dev.resume()
        self.mode=''
        if self.trainer:
            self.trainer.kill()
            self.trainer.wait()
            self.trainer=None
        self.tmp.unlink(missing_ok=True)

    def finish(self, why='Recording stopped'):
        if not self.mode:
            raise ValueError('Recording has already stopped.')
        self.dev.resume()
        self.mode=''
        self.message=why+'. Practice gestures appear in Review.'
        if self.trainer:
            try:
                self.trainer.stdin.close()
                if self.trainer.wait(timeout=8) in (0,2) and self.tmp.exists():
                    os.replace(self.tmp,self.draft)
                    self.message=f'{why}. Saved a draft from {self.samples:,} readings. Your settings are unchanged.'
                else:
                    self.message='No useful signal recorded. Try a longer session with normal movement.'
            except (OSError,subprocess.SubprocessError):
                self.message='Recording interrupted. The current model is unchanged.'
            finally:
                self.cancel()
        self.refresh()

    def drop_draft(self):
        self.draft.unlink(missing_ok=True)
        self.base.unlink(missing_ok=True)

    def configure(self, op, gain):
        previous=self.current_model()
        before=self.dev.gain
        data=previous
        if op=='restore':
            saved=json.loads(self.previous.read_bytes())
            data=bytes.fromhex(saved['data'])
            gain=saved['gain']
        elif op=='apply-room':
            self.verify_origin()
            if not self.pending or self.pending['dips']<=self.room['dips']:
                raise ValueError('No new room dips yet. Keep recording while people move around.')
            data=self.draft.read_bytes()
            gain=before
        if type(gain) not in (int,float) or not .5<=gain<=4:
            raise ValueError('Sensitivity must be between 0.5 and 4.')
        if data==previous and gain==before:
            self.message='Already selected.'
            return
        if data:
            atomic(self.tmp,data)
            rc=subprocess.run([str(BASE/'wifi-button'),'--mode','ai','--model',str(self.tmp),
                '--sensitivity',str(gain),'--replay'],stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=4).returncode
            self.tmp.unlink(missing_ok=True)
            if rc:
                raise ValueError(f'This sensitivity requires {need(gain)} usable dips in a valid profile.')
        self.reserve_device()
        try:
            checkpoint=json.dumps(dict(gain=before,data=previous.hex()))
            def apply(value,model):
                if model:
                    atomic(self.dev.model,model)
                else:
                    self.dev.model.unlink(missing_ok=True)
                self.dev.select(value)
            saved=self.previous.read_bytes() if self.previous.exists() else None
            atomic(self.previous,checkpoint)
            try:
                apply(gain,data)
            except BaseException:
                apply(before,previous)
                if saved is not None:
                    atomic(self.previous,saved)
                else:
                    self.previous.unlink(missing_ok=True)
                raise
            if op=='apply-room':
                self.drop_draft()
            if op=='restore':
                self.previous.unlink(missing_ok=True)
            self.trace.clear()
            self.phase=0
            self.refresh()
            if op=='apply-room':
                self.message=f'Room AI updated with {self.room["dips"]} total dips at {gain:g}×. Ready in about 11 seconds.'
            else:
                self.message='Saved on the device. Allow 11 seconds to relearn the signal.'
        finally:
            self.dev.resume()

    def preview(self):
        self.proposal=None
        groups=[labelled(self.bank,held) for held in (False,True)]
        results=[[labels['report'](rows,self.profile)] for rows in groups]
        try:
            proposal=self.store.fit(self.bank)
        except ValueError as err:
            # Keep the existing results visible even when no fit is possible.
            return dict(results=results,reason=str(err)[:220],revision=self.revision)
        for result,rows in zip(results,groups):
            result.append(labels['report'](rows,proposal))
        conflict=any(prediction(proposal,r)!=bool(r['label']) for r in groups[1])
        if not conflict and proposal!=self.profile:
            self.proposal=proposal
        return dict(results=results,conflict=conflict,same=proposal==self.profile,revision=self.revision)

    def request(self, req):
        self.last=CLOCK()
        # Roll over even if the panel stays open with no new activity.
        if self.review_day!=date.today():
            self.refresh()
        op=req['op']
        if op=='state':
            return self.state()
        if op=='close':
            if self.mode:
                self.finish()
            self.closed=True
            return {'closed':True}
        if op=='stop':
            self.finish()
            return self.state()
        if op=='card':
            ids=self.queue if req.get('onlyNew') else self.order
            if not ids:
                return {'count':0}
            index=req.get('index',0)
            if type(index)!=int:
                raise ValueError('Invalid card.')
            # A new press can shift the list between seeing a card and clicking
            # Next. Move relative to the visible card while it is still in range.
            if 'anchor' in req:
                anchor=req['anchor']
                index=ids.index(anchor)+index if anchor in ids else 0
            index=max(0,min(index,len(ids)-1))
            key=ids[index]
            r=self.bank[key]
            card={k:r.get(k) for k in ('name','label','chart','reserve','drop','seen')}
            # Adapters can relabel earlier outcomes without rewriting saved examples.
            action=r.get('action')
            card['action']=getattr(self.dev,'review_names',{}).get(action,action)
            return dict(index=index,count=len(ids),key=key,card=card,
                        accepts=prediction(self.profile,r),revision=self.revision)
        if self.mode:
            raise ValueError('Finish recording first.')
        if req.get('revision')!=self.revision:
            raise ValueError('The session changed on another screen. Refresh and try again.')
        if op=='start':
            self.record(req['mode'],req['duration'])
        elif op=='discard':
            self.drop_draft()
            self.message='Room draft deleted. The active profile is unchanged.'
            self.refresh()
        elif op in ('gain','restore','apply-room'):
            self.configure(op,req.get('gain'))
        elif op=='label':
            if req['key'] not in self.order:
                raise ValueError('This candidate is no longer in today’s review.')
            row=self.bank[req['key']]
            value=req['label']
            if (value is not None and (type(value)!=int or value not in (0,1))) or type(req['reserve'])!=bool:
                raise ValueError('Choose cover, accident or unsure.')
            updated=dict(row,label=value,reserve=req['reserve'],seen=True)
            bank={**self.bank,req['key']:updated}
            self.store.save(bank)
            self.bank=bank
            self.refresh()
        elif op=='fit':
            return self.preview()
        elif op in ('apply-labels','undo-labels','original'):
            if op=='apply-labels' and not self.proposal:
                raise ValueError('Preview a compatible model first.')
            model=self.store.backup.read_text() if op=='undo-labels' else self.proposal if op=='apply-labels' else ''
            self.store.replace(model)
            try:
                self.dev.labels_changed()
            except BaseException:
                self.store.replace(self.profile)
                self.dev.labels_changed()
                raise
            if self.dev.standalone:
                self.phase=0
                self.trace.clear()
            self.refresh()
            self.message='Filter saved for the next candidate.'
        else:
            raise ValueError('Unknown control.')
        return self.state()
