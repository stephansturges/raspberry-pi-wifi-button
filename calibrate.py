#!/usr/bin/env python3
"""Optional LAN controller for a standalone Linux button. Start with make panel."""
from collections import deque
from pathlib import Path
import argparse
import fcntl
import os
import runpy
import select
import socket
import statistics
import subprocess
import sys
import time

BASE = Path(__file__).resolve().parent
PANEL = runpy.run_path(str(BASE / 'panel.py'))


class LinuxButton:
    standalone = True
    review_names = {'Practice · would trigger':'Practice · press detected'}
    name = socket.gethostname().split('.')[0]
    tick = .12

    def __init__(self, path, interface):
        self.data = path
        self.interface = interface
        self.model = path/'wifi-button.model'
        self.store = PANEL['Review'](path,path/'wifi-button.review',BASE/'wifi-review-fit')
        self.setting = path/'sensitivity'
        self.gain = float(self.setting.read_text()) if self.setting.exists() else 1.0
        self.reader = None
        self.new = {}
        self.practice = False
        self.window = deque(maxlen=110)

    @property
    def ai(self):
        return self.model.is_file()

    def listen(self,lock):
        # Replace this process. No Python or HTTP remains in the action path.
        cmd = [str(BASE/'wifi-button'),'--sensitivity',str(self.gain)]
        if self.ai:
            cmd += ['--mode','ai','--model',str(self.model)]
            if self.store.profile.exists():
                cmd += ['--review',str(self.store.profile)]
        else:
            cmd += ['--mode','classic']
        os.set_inheritable(lock,True)
        os.execv(cmd[0],cmd+['--',self.interface])

    def open(self):
        self.close()
        self.window.clear()
        self.partial=b''
        self.phase=0
        review = self.store.profile
        self.reader = subprocess.Popen([str(BASE/'panel-reader'),self.interface,str(self.gain),
            str(self.model) if self.ai else '', str(review) if review.exists() else ''],
            stdin=subprocess.DEVNULL,stdout=subprocess.PIPE)
        if not select.select([self.reader.stdout],[],[],3)[0] or self.reader.poll() is not None:
            self.close()
            raise ValueError('Check the local profile and Wi-Fi interface.')

    def close(self):
        if self.reader:
            self.reader.terminate()
            try:
                self.reader.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.reader.kill()
                self.reader.wait()
            self.reader.stdout.close()
            self.reader=None

    def read(self):
        if self.reader is None or not select.select([self.reader.stdout],[],[],0)[0]:
            return
        batch=os.read(self.reader.stdout.fileno(),16384)
        if not batch:
            self.close()
            raise ValueError('The Wi-Fi reader stopped. Start calibration again.')
        *rows,self.partial=(self.partial+batch).split(b'\n')
        for line in rows:
            stamp,db,flags,event,*info=line.split()
            t,db,flags,event=float(stamp),int(db),int(flags),int(event)
            if flags&7 or not db:
                self.window.clear()
            self.window.append((t,db))
            if event in (1,3,4,5,7,10) or (event==9 and self.phase==2):
                self.phase=1
            elif event==8:
                self.phase=0
            elif event==2:
                self.phase=2
            elif event==6:
                self.phase=3
            if info and self.practice and t>=self.began:
                duration,depth,*x=map(float,info)
                epoch=time.time()-(time.monotonic()-t)
                chart=[]
                for i in range(-10,10):
                    left=t-duration+i*.2-.025
                    values=[y for at,y in self.window if left<=at<left+.2 and y]
                    if not values:
                        chart=None
                        break
                    chart.append(statistics.median(values))
                self.new[str(round(epoch*1e6))]=dict(
                    name=time.strftime('%Y-%m-%d %H:%M:%S',time.localtime(epoch)),
                    epoch=epoch,drop=depth,chart=chart,x=x,label=None,reserve=False,
                    action='Practice · press detected' if event==6 else 'Practice · filtered')
            yield t,db,flags,self.phase,event

    def collect(self,bank):
        if not self.new:
            return False
        bank.update(self.new)
        self.new.clear()
        return True

    def pause(self):
        pass  # The standalone reader has no action output.

    def start_recording(self,mode):
        self.practice=True
        self.began=time.monotonic()

    def resume(self):
        self.practice=False

    def select(self,gain):
        self.gain=gain
        self.open()
        PANEL['atomic'](self.setting,f'{gain:g}\n')

    def labels_changed(self):
        self.open()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('interface',nargs='?',default='wlan0')
    parser.add_argument('--data',type=Path,default=Path('.button'),help='private settings folder')
    parser.add_argument('--listen',action='store_true',help='run the C listener using saved settings')
    args=parser.parse_args()
    if os.getuid()==0:
        raise ValueError('Use a regular account. The standalone panel needs no sudo.')
    os.umask(0o077)
    data=args.data.resolve()
    data.mkdir(mode=0o700,parents=True,exist_ok=True)
    s=data.stat()
    if s.st_uid!=os.getuid() or s.st_mode & 0o077:
        raise ValueError('Choose a private data folder accessible only to your account.')
    with (data/'lock').open('a') as lock:
        try:
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        except BlockingIOError:
            raise ValueError('Close the other listener or calibration session first.')
        button=LinuxButton(data,args.interface)
        if args.listen:
            button.listen(lock.fileno())
        for name in ('panel-reader','wifi-review-fit','wifi-button'):
            if not os.access(BASE/name,os.X_OK):
                raise ValueError('Run make panel first.')
        button.open()
        try:
            PANEL['serve'](button,args.interface)
        finally:
            button.close()


if __name__=='__main__':
    try:
        main()
    except (OSError,ValueError,subprocess.SubprocessError) as err:
        sys.exit(str(err))
