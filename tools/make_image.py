"""Joins the bootloader, partition table and app into one file that is written
at address 0, so a board can be set up with a single flash step.

Run after `pio run`:  python tools/make_image.py [output.bin]
Set PIO_ENV to pick the board (es3c28p, the default, or crowpanel35).
"""
import glob
import os
import subprocess
import sys

# chip, flash mode, flash speed, flash size, where the bootloader goes
BOARDS = {
    'es3c28p': ('esp32s3', 'dio', '80m', '16MB', '0x0'),
    'crowpanel35': ('esp32', 'keep', 'keep', '8MB', '0x1000'),
}

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
env = os.environ.get('PIO_ENV', 'es3c28p')
if env not in BOARDS:
    sys.exit('Unknown board %s: add it to BOARDS in tools/make_image.py' % env)
chip, mode, speed, size, boot_at = BOARDS[env]
build = os.path.join(root, '.pio', 'build', env)
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(build, 'mtg-life.bin')

boot_app0 = glob.glob(os.path.join(os.path.expanduser('~'), '.platformio', 'packages',
                                   'framework-arduinoespressif32*', 'tools', 'partitions',
                                   'boot_app0.bin'))
if not boot_app0:
    sys.exit('boot_app0.bin not found: run `pio run` first')

os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
subprocess.check_call([
    sys.executable, '-m', 'esptool', '--chip', chip, 'merge_bin', '-o', out,
    '--flash_mode', mode, '--flash_freq', speed, '--flash_size', size,
    boot_at, os.path.join(build, 'bootloader.bin'),
    '0x8000', os.path.join(build, 'partitions.bin'),
    '0xe000', boot_app0[0],
    '0x10000', os.path.join(build, 'firmware.bin'),
])
print('wrote', out)
