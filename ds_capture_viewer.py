#!/usr/bin/env python3
"""
DS Screen Capture Viewer
Reads raw RGB555 frames from DS via USB CDC (serial) and displays them.

Usage:
    python ds_capture_viewer.py [COM_PORT]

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

# Frame constants — must match DS firmware
FRAME_MAGIC = 0x43465344  # "DSFC"
FRAME_HEADER_SIZE = 12
SCREEN_WIDTH = 256
SCREEN_HEIGHT = 192
FRAME_WIDTH = 256
FRAME_HEIGHT = 384
FRAME_BPP = 2
SINGLE_SCREEN_SIZE = SCREEN_WIDTH * SCREEN_HEIGHT * FRAME_BPP  # 98304
FRAME_DATA_SIZE = FRAME_WIDTH * FRAME_HEIGHT * FRAME_BPP       # 196608

WINDOW_SCALE = 2


def rgb555_to_bgr888(data, width, height):
    arr = np.frombuffer(data, dtype=np.uint16).reshape((height, width))
    r = ((arr & 0x001F) << 3).astype(np.uint8)
    g = (((arr >> 5) & 0x1F) << 3).astype(np.uint8)
    b = (((arr >> 10) & 0x1F) << 3).astype(np.uint8)
    return np.stack([b, g, r], axis=-1)


def find_sync(ser):
    buf = bytearray()
    magic_bytes = struct.pack('<I', FRAME_MAGIC)
    for _ in range(FRAME_DATA_SIZE * 2):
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
    if len(sys.argv) < 2:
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
        port = sys.argv[1]

    print(f"Opening {port}...")
    ser = serial.Serial(port, baudrate=115200, timeout=2)

    print("Waiting for frames... (press Q to quit)")

    window_name = "DS Screen Capture"
    cv2.namedWindow(window_name, cv2.WINDOW_NORMAL)
    cv2.resizeWindow(window_name, FRAME_WIDTH * WINDOW_SCALE, FRAME_HEIGHT * WINDOW_SCALE)

    frame_count = 0
    fps_timer = time.time()
    fps = 0.0
    synced = False

    try:
        while True:
            if not synced:
                print("Searching for sync...")
                if not find_sync(ser):
                    print("Sync timeout, retrying...")
                    continue
                synced = True
                print("Synced!")

            try:
                if frame_count > 0:
                    header_data = read_exact(ser, FRAME_HEADER_SIZE)
                    magic = struct.unpack_from('<I', header_data, 0)[0]
                    if magic != FRAME_MAGIC:
                        print(f"Lost sync! 0x{magic:08X}")
                        synced = False
                        continue
                    frame_num = struct.unpack_from('<I', header_data, 8)[0]
                else:
                    rest = read_exact(ser, FRAME_HEADER_SIZE - 4)
                    frame_num = struct.unpack_from('<I', rest, 4)[0]

                frame_data = read_exact(ser, SINGLE_SCREEN_SIZE * 2)

                top_bgr = rgb555_to_bgr888(frame_data[:SINGLE_SCREEN_SIZE],
                                            SCREEN_WIDTH, SCREEN_HEIGHT)
                bot_bgr = rgb555_to_bgr888(frame_data[SINGLE_SCREEN_SIZE:],
                                            SCREEN_WIDTH, SCREEN_HEIGHT)

                combined = np.vstack([top_bgr, bot_bgr])

                frame_count += 1
                now = time.time()
                elapsed = now - fps_timer
                if elapsed >= 1.0:
                    fps = frame_count / elapsed
                    frame_count = 0
                    fps_timer = now

                cv2.putText(combined, f"FPS: {fps:.1f}  Frame: {frame_num}",
                            (5, 15), cv2.FONT_HERSHEY_SIMPLEX, 0.4,
                            (0, 255, 0), 1)

                cv2.imshow(window_name, combined)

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
