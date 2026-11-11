# Creates ~/tree50k: 500 folders with 100 small files each (50 000 files), for the
# phase 7 measurements (R-NF-*). Runs inside the test sshd container.
import os

for d in range(500):
    p = os.path.expanduser('~/tree50k/dir%03d/sub%d' % (d, d % 7))
    os.makedirs(p, exist_ok=True)
    for f in range(100):
        with open(p + '/file%03d.txt' % f, 'w') as fh:
            fh.write('hello\n')
