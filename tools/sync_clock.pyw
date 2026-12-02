"""Set the local wind-tunnel display's time from this Windows computer."""
import ctypes
import subprocess
import sys
import time
from pathlib import Path

def message(text, error=False):
    if "--quiet" in sys.argv:
        print(text)
    else:
        ctypes.windll.user32.MessageBoxW(None, text, "风洞试验台 · USB 校时", 0x10 if error else 0x40)

def wait_reply(port, prefix, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        line = port.readline()
        if prefix in line:
            return line[line.index(prefix):].decode("ascii", errors="replace").strip()
    return ""

def run():
    try:
        import serial
        from serial.tools import list_ports
    except ImportError:
        helper = Path(__file__).resolve().parents[3] / "tools/python/v6.1.1/venv/Scripts/pythonw.exe"
        if helper.exists() and helper.resolve() != Path(sys.executable).resolve():
            subprocess.Popen([str(helper), str(Path(__file__).resolve()), *sys.argv[1:]],
                             creationflags=subprocess.CREATE_NO_WINDOW)
            return 0
        message("请用安装目录中的 ESP-IDF Python 打开此工具。", True)
        return 1
    for info in list_ports.comports():
        if (info.vid, info.pid) != (0x303A, 0x1001):
            continue
        try:
            with serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=1) as port:
                port.port = info.device
                port.dtr = False
                port.rts = False
                port.open()
                port.reset_input_buffer()
                port.write(b"\nWT-INFO\n")
                if not wait_reply(port, b"WT-INFO wind_tunnel_7b", 2.2):
                    continue
                seconds = int(time.time())
                port.write(f"WT-TIME {seconds}\n".encode("ascii"))
                if wait_reply(port, f"WT-CLOCK-OK {seconds}".encode(), 2.2):
                    message(f"{info.device} 上的风洞试验台已与电脑校时。")
                    return 0
        except (OSError, serial.SerialException):
            continue
    message("没有收到风洞试验台的回复。请接好板上的 USB 口，并关闭占用串口的监视器。", True)
    return 1

if __name__ == "__main__":
    raise SystemExit(run())
