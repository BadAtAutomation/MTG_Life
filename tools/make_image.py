"""Joins the bootloader, partition table and app into one file that is written
at address 0, so a board can be set up with a single flash step.

Run after `pio run`:  python tools/make_image.py [output.bin]
"""
import glob
import os
import subprocess
import sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
build = os.path.join(root, '.pio', 'build', os.environ.get('PIO_ENV', 'esp32s3'))
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(build, 'mtg-life.bin')

boot_app0 = glob.glob(os.path.join(os.path.expanduser('~'), '.platformio', 'packages',
                                   'framework-arduinoespressif32*', 'tools', 'partitions',
                                   'boot_app0.bin'))
if not boot_app0:
    sys.exit('boot_app0.bin not found: run `pio run` first')

os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
subprocess.check_call([
    sys.executable, '-m', 'esptool', '--chip', 'esp32s3', 'merge_bin', '-o', out,
    '--flash_mode', 'dio', '--flash_freq', '80m', '--flash_size', '16MB',
    '0x0', os.path.join(build, 'bootloader.bin'),
    '0x8000', os.path.join(build, 'partitions.bin'),
    '0xe000', boot_app0[0],
    '0x10000', os.path.join(build, 'firmware.bin'),
])
print('wrote', out)
