#!/usr/bin/env python3
"""
GBA Screen Capture Viewer
Reads raw RGB555 frames from DS (GBA mode) via USB CDC and displays them.

Usage:
    python gba_capture_viewer.py [COM_PORT]

Dependencies:
    pip install pyserial numpy opencv-python
"""

import sys
import struct
import time
import numpy as np
import cv2
import serial
import serial.tools.list_ports

FRAME_MAGIC = 0x43465344  # "DSFC"
FRAME_HEADER_SIZE = 12
SCREEN_WIDTH = 256
SCREEN_HEIGHT = 192
FRAME_SIZE = SCREEN_WIDTH * SCREEN_HEIGHT * 2  # 98304

# GBA native res within DS screen (centered with borders)
GBA_WIDTH = 240
GBA_HEIGHT = 160
GBA_X_OFFSET = (SCREEN_WIDTH - GBA_WIDTH) // 2    # 8
GBA_Y_OFFSET = (SCREEN_HEIGHT - GBA_HEIGHT) // 2  # 16

WINDOW_SCALE = 3


def rgb555_to_bgr888(data, width, height):
    arr = np.frombuffer(data, dtype=np.uint16).reshape((height, width))
    r = ((arr & 0x001F) << 3).astype(np.uint8)
    g = (((arr >> 5) & 0x1F) << 3).astype(np.uint8)
    b = (((arr >> 10) & 0x1F) << 3).astype(np.uint8)
    return np.stack([b, g, r], axis=-1)


def find_sync(ser):
    buf = bytearray()
    magic_bytes = struct.pack('<I', FRAME_MAGIC)
    for _ in range(FRAME_SIZE * 3):
        byte = ser.read(1)
        if len(byte) == 0:
            return False
        buf.append(byte[0])
        if len(buf) > 4:
            buf.pop(0)
        if bytes(buf) == magic_bytes:
            return True
    return False


def read_exact(ser, n):
    data = bytearray()
    while len(data) < n:
        chunk = ser.read(n - len(data))
        if len(chunk) == 0:
            raise TimeoutError(f"Timeout: got {len(data)}/{n} bytes")
        data.extend(chunk)
    return bytes(data)


def main():
    crop_gba = '--crop' in sys.argv or '-c' in sys.argv
    args = [a for a in sys.argv[1:] if not a.startswith('-')]

    if not args:
        ports = list(serial.tools.list_ports.comports())
        if not ports:
            print("No serial ports found!")
            sys.exit(1)
        print("Available ports:")
        for p in ports:
            print(f"  {p.device}: {p.description}")
        port = ports[0].device
        print(f"\nUsing: {port}")
    else:
        port = args[0]

    print(f"Opening {port}...")
    ser = serial.Serial(port, baudrate=115200, timeout=2)

    if crop_gba:
        print(f"GBA crop mode: {GBA_WIDTH}x{GBA_HEIGHT}")
        win_w, win_h = GBA_WIDTH * WINDOW_SCALE, GBA_HEIGHT * WINDOW_SCALE
    else:
        print(f"Full DS screen: {SCREEN_WIDTH}x{SCREEN_HEIGHT}")
        win_w, win_h = SCREEN_WIDTH * WINDOW_SCALE, SCREEN_HEIGHT * WINDOW_SCALE

    print("Waiting for frames... (Q to quit)")

    window_name = "GBA Screen Capture"
    cv2.namedWindow(window_name, cv2.WINDOW_NORMAL)
    cv2.resizeWindow(window_name, win_w, win_h)

    frame_count = 0
    fps_timer = time.time()
    fps = 0.0
    synced = False
    need_short_header = False
    total_bytes = 0
    bw_timer = time.time()

    try:
        while True:
            if not synced:
                print("Searching for sync...")
                if not find_sync(ser):
                    print("Sync timeout, retrying...")
                    continue
                synced = True
                need_short_header = True  # find_sync consumed the magic
                print("Synced!")

            try:
                if need_short_header:
                    # find_sync already consumed the 4-byte magic
                    rest = read_exact(ser, FRAME_HEADER_SIZE - 4)
                    frame_num = struct.unpack_from('<I', rest, 4)[0]
                    need_short_header = False
                else:
                    header_data = read_exact(ser, FRAME_HEADER_SIZE)
                    magic = struct.unpack_from('<I', header_data, 0)[0]
                    if magic != FRAME_MAGIC:
                        print(f"Lost sync! 0x{magic:08X}")
                        synced = False
                        continue
                    frame_num = struct.unpack_from('<I', header_data, 8)[0]

                frame_data = read_exact(ser, FRAME_SIZE)
                total_bytes += FRAME_SIZE + FRAME_HEADER_SIZE

                img = rgb555_to_bgr888(frame_data, SCREEN_WIDTH, SCREEN_HEIGHT)

                if crop_gba:
                    img = img[GBA_Y_OFFSET:GBA_Y_OFFSET+GBA_HEIGHT,
                              GBA_X_OFFSET:GBA_X_OFFSET+GBA_WIDTH]

                frame_count += 1
                now = time.time()
                elapsed = now - fps_timer
                if elapsed >= 1.0:
                    fps = frame_count / elapsed
                    bw = total_bytes / (now - bw_timer) / 1024
                    frame_count = 0
                    fps_timer = now
                    total_bytes = 0
                    bw_timer = now
                    print(f"FPS: {fps:.1f}  BW: {bw:.0f} KB/s  Frame: {frame_num}")

                cv2.putText(img, f"FPS: {fps:.1f}  #{frame_num}",
                            (5, 15), cv2.FONT_HERSHEY_SIMPLEX, 0.4,
                            (0, 255, 0), 1)

                cv2.imshow(window_name, img)

            except TimeoutError as e:
                print(f"Timeout: {e}")
                synced = False
                continue

            key = cv2.waitKey(1) & 0xFF
            if key == ord('q') or key == 27:
                break

    except KeyboardInterrupt:
        print("\nInterrupted.")
    finally:
        ser.close()
        cv2.destroyAllWindows()
        print("Done.")


if __name__ == '__main__':
    main()
