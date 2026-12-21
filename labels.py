"""On-device label cards. Shared by the terminal and browser controllers."""
import json
import os
import subprocess
import tempfile
from pathlib import Path


def atomic(path, content, mode=0o600):
    fd, temp = tempfile.mkstemp(dir=path.parent, prefix='.review-')
    try:
        with os.fdopen(fd, 'wb' if isinstance(content,bytes) else 'w') as f:
            f.write(content)
            f.flush()
            os.fchmod(f.fileno(),mode)
            os.fsync(f.fileno())
        os.replace(temp,path)
    finally:
        Path(temp).unlink(missing_ok=True)


def prediction(profile,row):
    if not profile:
        return True
    version,*numbers = profile.split()
    if version!='WBR1' or len(numbers)!=4:
        raise ValueError('Unrecognized label model')
    a,b,c,bound = map(float,numbers)
    return sum(k*v for k,v in zip((a,b,c),row['x'])) >= bound


def labelled(bank,reserve=False):
    return [r for r in bank.values() if r['label'] in (0,1) and r['reserve']==reserve]


def report(rows,profile):
    yes = [prediction(profile,r) for r in rows if r['label']==1]
    no = [prediction(profile,r) for r in rows if r['label']==0]
    return f'{sum(yes)}/{len(yes)} covers kept · {no.count(False)}/{len(no)} accidents blocked'


def unseen(bank):
    return [k for k,r in bank.items() if r['label'] is None and not r.get('seen')]


class Review:
    def __init__(self, data, profile, trainer, mode=0o600):
        self.labels = data / 'labels.json'
        self.backup = data / 'previous.review'
        self.profile, self.trainer, self.mode = profile, trainer, mode

    def load(self):
        return json.loads(self.labels.read_text()) if self.labels.exists() else {}

    def save(self, bank):
        atomic(self.labels,json.dumps(bank,allow_nan=False,separators=(',',':'))+'\n')


    def active(self):
        try:
            return self.profile.read_text()
        except FileNotFoundError:
            return ''


    def fit(self, bank):
        rows = labelled(bank)
        payload = ''.join(str(r['label'])+' '+' '.join(str(v) for v in r['x'])+'\n' for r in rows)
        task = subprocess.run([str(self.trainer)],text=True,input=payload,capture_output=True,timeout=30)
        if task.returncode or not task.stdout.startswith('WBR1 '):
            raise ValueError(task.stderr.strip() or 'No model produced.')
        return task.stdout


    def replace(self, new):
        old=self.active()
        if old==new:
            return
        atomic(self.backup,old)
        if new:
            atomic(self.profile,new,self.mode)
        else:
            self.profile.unlink(missing_ok=True)
