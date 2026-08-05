#!/usr/bin/env python3
"""
GBA Screen Capture Viewer
Reads RGB332 frames from DS (GBA mode) via USB CDC and displays them.
Supports both full frames (DSFC) and delta-compressed frames (DSFD).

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

FRAME_MAGIC = 0x43465344  # "DSFC" — full frame (legacy)
DELTA_MAGIC = 0x44465344  # "DSFD" — delta frame
FRAME_HEADER_SIZE = 12
DELTA_HEADER_SIZE = 36
FRAME_WIDTH = 240
FRAME_HEIGHT = 160
FRAME_SIZE = FRAME_WIDTH * FRAME_HEIGHT  # 38400 (1 byte per pixel, RGB332)
BLOCK_W, BLOCK_H = 16, 16

WINDOW_SCALE = 3

# Magic bytes for scanning (little-endian)
MAGIC_DSFC_BYTES = struct.pack('<I', FRAME_MAGIC)
MAGIC_DSFD_BYTES = struct.pack('<I', DELTA_MAGIC)


def rgb332_to_bgr888(arr):
    r = ((arr >> 5) & 0x07) * 36        # 3 bits → 0-252
    g = ((arr >> 2) & 0x07) * 36        # 3 bits → 0-252
    b = (arr & 0x03) * 85               # 2 bits → 0-255
    return np.stack([b, g, r], axis=-1).astype(np.uint8)


class DeltaDecoder:
    def __init__(self, width, height):
        self.width = width
        self.height = height
        self.framebuf = np.zeros((height, width), dtype=np.uint8)
        self.dirty_count = 0

    def decode_full(self, frame_data):
        """Decode a legacy full frame (DSFC)."""
        self.framebuf = np.frombuffer(frame_data, dtype=np.uint8).reshape(
            (self.height, self.width)).copy()
        self.dirty_count = (self.width // BLOCK_W) * (self.height // BLOCK_H)
        return self.framebuf

    def decode_delta(self, data):
        """Decode a delta frame (DSFD). data starts after the 4-byte magic."""
        w, h = struct.unpack_from('<HH', data, 0)
        frame_num = struct.unpack_from('<I', data, 4)[0]
        payload_size = struct.unpack_from('<H', data, 8)[0]
        cols = data[10]
        rows = data[11]
        bitmap = data[12:32]  # 20 bytes

        offset = 32  # relative to data (which starts at byte 4 of packet)
        self.dirty_count = 0

        for by in range(rows):
            for bx in range(cols):
                idx = by * cols + bx
                if not (bitmap[idx // 8] & (1 << (idx % 8))):
                    continue

                self.dirty_count += 1
                encoding = data[offset]
                offset += 1

                if encoding == 0x00:  # RAW
                    block = np.frombuffer(
                        data[offset:offset + 256],
                        dtype=np.uint8).reshape(BLOCK_H, BLOCK_W)
                    offset += 256
                else:  # RLE
                    pixels = []
                    while len(pixels) < 256:
                        count = data[offset]
                        offset += 1
                        value = data[offset]
                        offset += 1
                        pixels.extend([value] * count)
                    block = np.array(
                        pixels[:256], dtype=np.uint8).reshape(BLOCK_H, BLOCK_W)

                y0 = by * BLOCK_H
                x0 = bx * BLOCK_W
                self.framebuf[y0:y0 + BLOCK_H, x0:x0 + BLOCK_W] = block

        return self.framebuf, frame_num


class FrameReader:
    """Buffered frame reader with robust sync recovery."""

    def __init__(self, ser):
        self.ser = ser
        self.buf = bytearray()

    def _fill(self, n):
        """Ensure at least n bytes in buffer."""
        while len(self.buf) < n:
            chunk = self.ser.read(max(n - len(self.buf), 1024))
            if len(chunk) == 0:
                raise TimeoutError(f"Timeout: need {n}, have {len(self.buf)}")
            self.buf.extend(chunk)

    def _consume(self, n):
        """Read and remove n bytes from buffer."""
        self._fill(n)
        data = bytes(self.buf[:n])
        del self.buf[:n]
        return data

    def find_sync(self):
        """Scan for DSFC or DSFD magic in stream. Returns magic value or None."""
        # Discard stale data from serial buffer
        self.ser.reset_input_buffer()
        self.buf.clear()

        scanned = 0
        max_scan = FRAME_SIZE * 4  # scan up to ~4 frames worth

        while scanned < max_scan:
            # Read a chunk
            chunk = self.ser.read(min(4096, max_scan - scanned))
            if len(chunk) == 0:
                return None
            self.buf.extend(chunk)
            scanned += len(chunk)

            # Search for magic in buffer
            pos_c = self.buf.find(MAGIC_DSFC_BYTES)
            pos_d = self.buf.find(MAGIC_DSFD_BYTES)

            # Pick whichever comes first
            pos = -1
            magic = None
            if pos_c >= 0 and (pos_d < 0 or pos_c <= pos_d):
                pos = pos_c
                magic = FRAME_MAGIC
            elif pos_d >= 0:
                pos = pos_d
                magic = DELTA_MAGIC

            if pos >= 0:
                # Discard everything before the magic, keep everything after
                del self.buf[:pos + 4]  # consume magic bytes too
                return magic

        return None

    def read_frame(self, magic):
        """Read a complete frame given its magic type. Returns (magic, data) or raises."""
        if magic == DELTA_MAGIC:
            rest = self._consume(DELTA_HEADER_SIZE - 4)
            payload_size = struct.unpack_from('<H', rest, 8)[0]
            if payload_size > 0:
                payload = self._consume(payload_size)
            else:
                payload = b''
            return magic, rest + payload
        else:
            rest = self._consume(FRAME_HEADER_SIZE - 4)
            frame_data = self._consume(FRAME_SIZE)
            return magic, rest + frame_data

    def try_read_next(self):
        """Try to read the next magic + frame. Returns (magic, data) or None on sync loss."""
        try:
            magic_data = self._consume(4)
        except TimeoutError:
            return None

        magic = struct.unpack_from('<I', magic_data, 0)[0]

        if magic == DELTA_MAGIC or magic == FRAME_MAGIC:
            return self.read_frame(magic)

        # Lost sync — put bytes back and rescan
        return None


def main():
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

    print(f"GBA capture: {FRAME_WIDTH}x{FRAME_HEIGHT} RGB332 (delta)")
    win_w, win_h = FRAME_WIDTH * WINDOW_SCALE, FRAME_HEIGHT * WINDOW_SCALE

    print("Waiting for frames... (Q to quit)")

    window_name = "GBA Screen Capture"
    cv2.namedWindow(window_name, cv2.WINDOW_NORMAL)
    cv2.resizeWindow(window_name, win_w, win_h)

    decoder = DeltaDecoder(FRAME_WIDTH, FRAME_HEIGHT)
    reader = FrameReader(ser)
    frame_count = 0
    fps_timer = time.time()
    fps = 0.0
    synced = False
    total_bytes = 0
    bw_timer = time.time()
    sync_losses = 0

    try:
        while True:
            if not synced:
                sync_magic = reader.find_sync()
                if sync_magic is None:
                    print("Sync timeout, retrying...")
                    continue
                synced = True
                fmt = 'delta' if sync_magic == DELTA_MAGIC else 'full'
                print(f"Synced! ({fmt})")

                # Read the first frame (magic already consumed by find_sync)
                try:
                    _, data = reader.read_frame(sync_magic)
                except TimeoutError:
                    synced = False
                    continue

                if sync_magic == DELTA_MAGIC:
                    frame_buf, frame_num = decoder.decode_delta(data)
                    payload_size = struct.unpack_from('<H', data, 8)[0]
                    total_bytes += DELTA_HEADER_SIZE + payload_size
                else:
                    frame_num = struct.unpack_from('<I', data, 4)[0]
                    frame_buf = decoder.decode_full(data[8:])
                    total_bytes += FRAME_HEADER_SIZE + FRAME_SIZE
            else:
                try:
                    result = reader.try_read_next()
                except TimeoutError:
                    synced = False
                    continue

                if result is None:
                    sync_losses += 1
                    if sync_losses % 10 == 1:
                        print(f"Resync... (losses: {sync_losses})")
                    synced = False
                    continue

                magic, data = result
                if magic == DELTA_MAGIC:
                    frame_buf, frame_num = decoder.decode_delta(data)
                    payload_size = struct.unpack_from('<H', data, 8)[0]
                    total_bytes += DELTA_HEADER_SIZE + payload_size
                else:
                    frame_num = struct.unpack_from('<I', data, 4)[0]
                    frame_buf = decoder.decode_full(data[8:])
                    total_bytes += FRAME_HEADER_SIZE + FRAME_SIZE

            img = rgb332_to_bgr888(frame_buf)

            frame_count += 1
            now = time.time()
            elapsed = now - fps_timer
            if elapsed >= 1.0:
                fps = frame_count / elapsed
                bw = total_bytes / (now - bw_timer) / 1024
                dirty = decoder.dirty_count
                frame_count = 0
                fps_timer = now
                total_bytes = 0
                bw_timer = now
                print(f"FPS: {fps:.1f}  BW: {bw:.0f} KB/s  "
                      f"Dirty: {dirty}/150  Frame: {frame_num}")

            cv2.putText(img, f"FPS: {fps:.1f}  #{frame_num}  "
                        f"D:{decoder.dirty_count}/150",
                        (5, 15), cv2.FONT_HERSHEY_SIMPLEX, 0.4,
                        (0, 255, 0), 1)

            cv2.imshow(window_name, img)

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
