# Full 16 MB flash backup of an ESP32-S3 over USB, for boards where esptool's stub stops
# answering on some reads (COM15, PROJECT_HISTORY 2026-10-08; 2026-12-02 a 4 KB read at
# 0x16F000 failed every time while 1 KB reads of it worked). The chip must already be in
# download mode (stub running is fine): every read connects without a reset. A failing read
# is retried once, then split in half, down to 512 bytes.
# Usage: python backup_flash.py COM15 D:\Backups\ETH_Touch_PWM\<folder>
import hashlib, os, subprocess, sys

PORT, OUT = sys.argv[1], sys.argv[2]
PY = os.path.expanduser(r"~\.platformio\penv\Scripts\python.exe")
ESPTOOL = os.path.expanduser(r"~\.platformio\packages\tool-esptoolpy\esptool.py")
SIZE, CHUNK, SMALLEST = 16 * 1024 * 1024, 256 * 1024, 512
os.makedirs(OUT, exist_ok=True)
tmp = os.path.join(OUT, "part.bin")
splits = 0

def read_once(offset, length):
    if os.path.exists(tmp):
        os.remove(tmp)
    cmd = [PY, ESPTOOL, "--chip", "esp32s3", "--port", PORT, "--baud", "921600",
           "--before", "no-reset", "--after", "no-reset", "read-flash", hex(offset), hex(length), tmp]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode == 0 and os.path.exists(tmp) and os.path.getsize(tmp) == length:
        return open(tmp, "rb").read()
    return None

def read(offset, length):
    global splits
    data = read_once(offset, length) or read_once(offset, length)
    if data is not None:
        return data
    if length <= SMALLEST:
        sys.exit("FAILED at 0x%06X (%d bytes): backup incomplete, nothing written" % (offset, length))
    splits += 1
    half = length // 2
    print("   0x%06X: %d bytes failed, splitting" % (offset, length), flush=True)
    return read(offset, half) + read(offset + half, half)

image = bytearray()
for off in range(0, SIZE, CHUNK):
    print("0x%06X" % off, flush=True)
    image += read(off, CHUNK)

path = os.path.join(OUT, "flash_16MB.bin")
open(path, "wb").write(image)
os.remove(tmp)
sha = hashlib.sha256(image).hexdigest()
open(path + ".sha256", "w").write(sha + "  flash_16MB.bin\n")
print("OK %s (%d bytes, %d splits) sha256 %s" % (path, len(image), splits, sha))
