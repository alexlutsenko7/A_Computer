#!/usr/bin/env python3
# amiga_mfm.py -- LAmiga PC test helper (amiga_test.cpp), an AmigaDOS floppy format coder of its own (not the firmware's):
#   gen DIR     the card's files (AMIGA/KICK.ROM, AMIGA/TEST.ADF, AMIGA/TEST.HDF) in DIR/tree, the reference ADF, write.mfm (track 3
#               with new data, as the Amiga's trackdisk writes it) and the ADF expected after that write
#   check DIR   decodes DIR/trackNNN.mfm (sync words, header and data checksums, track and sector numbers) against
#               the reference ADF
import os
import struct
import sys

SECTOR = 512
SECTORS = 11
ADF_LEN = 901120
KICK_LEN = 0x80000
SYNC = 0x4489
MASK = 0x55555555
WRITE_TRACK = 3
TRACKS = [0, 1, 80, 81, 159]


def adf_data():
    """the test floppy: every sector different"""
    return bytes(((i * 7) ^ (i >> 9) ^ (i >> 3)) & 255 for i in range(ADF_LEN))


def kick_data():
    """the test Kickstart (amiga_test.cpp computes the same)"""
    return bytes(((i * 13) + (i >> 11)) & 255 for i in range(KICK_LEN))


def odd_even(data):
    """bytes as two halves of data bits (odd bits, even bits), as longword-wise AmigaDOS does"""
    odd = bytes((b >> 1) & 0x55 for b in data)
    even = bytes(b & 0x55 for b in data)
    return odd + even


def add_clocks(data_bits, last):
    """MFM clock bits for a stream of data-bit bytes (data bits at 0x55): 1 between two zero data bits"""
    out = bytearray()
    for b in data_bits:
        v = b & 0x55
        for pos in (6, 4, 2, 0):
            bit = (v >> pos) & 1
            if last == 0 and bit == 0:
                v |= 1 << (pos + 1)
            last = bit
        out.append(v)
    return bytes(out), last


def checksum(longwords_bytes):
    """XOR of the data bits of the MFM longwords"""
    c = 0
    for i in range(0, len(longwords_bytes), 4):
        c ^= struct.unpack('>I', longwords_bytes[i:i + 4])[0]
    return c & MASK


def encode_sector(track, sector, data):
    """one sector: preamble, 2 syncs, info, label, header sum, data sum, data (1088 bytes)"""
    info = bytes([0xFF, track, sector, SECTORS - sector])
    info_oe = odd_even(info)
    label_oe = bytes(32)
    hsum = checksum(info_oe + label_oe)
    data_oe = odd_even(data)
    dsum = checksum(data_oe)
    bits = info_oe + label_oe + odd_even(struct.pack('>I', hsum)) + odd_even(struct.pack('>I', dsum)) + data_oe
    pre, last = add_clocks(bytes(4), 0)
    body, last = add_clocks(bits, 1)
    return pre + struct.pack('>HH', SYNC, SYNC) + body


def decode_track(mfm):
    """all sectors found in a track: {sector: (track, data)}; errors as a list"""
    found = {}
    errors = []
    i = 0
    while i + 2 + 1080 <= len(mfm):
        if struct.unpack('>H', mfm[i:i + 2])[0] != SYNC:
            i += 2
            continue
        i += 2
        if struct.unpack('>H', mfm[i:i + 2])[0] == SYNC:
            i += 2
        s = mfm[i:i + 1080]
        if len(s) < 1080:
            break
        lw = lambda o: struct.unpack('>I', s[o:o + 4])[0]
        info = ((lw(0) & MASK) << 1) | (lw(4) & MASK)
        fmt, trk, sec, _ = info.to_bytes(4, 'big')
        hsum = ((lw(40) & MASK) << 1) | (lw(44) & MASK)
        dsum = ((lw(48) & MASK) << 1) | (lw(52) & MASK)
        if hsum != checksum(s[0:40]):
            errors.append('header checksum, sector %d' % sec)
        if dsum != checksum(s[56:1080]):
            errors.append('data checksum, sector %d' % sec)
        data = bytes((((s[56 + k] & 0x55) << 1) | (s[568 + k] & 0x55)) for k in range(SECTOR))
        # MFM clock rule: no two 1 bits next to each other, except in the sync words
        for k in range(len(s) - 1):
            w = (s[k] << 8) | s[k + 1]
            if w & (w >> 1) & 0x7FFF:
                errors.append('MFM rule broken, sector %d byte %d' % (sec, k))
                break
        if fmt == 0xFF and sec not in found:
            found[sec] = (trk, data)
        i += 1080
    return found, errors


HDF_LEN = 2 * 1024 * 1024


def hdf_data():
    """the test hard disk image: sector n, byte i = (n * 7 + i * 3 + (n >> 8)) & 255 (amiga_test.cpp computes the same)"""
    return bytes((((o >> 9) * 7) + ((o & 511) * 3) + (o >> 17)) & 255 for o in range(HDF_LEN))


def gen(d):
    tree = os.path.join(d, 'tree', 'AMIGA')
    os.makedirs(tree, exist_ok=True)
    hdf = hdf_data()
    open(os.path.join(tree, 'TEST.HDF'), 'wb').write(hdf)
    # the image after the test's write (sectors 500, 501 written at 2000, 2001) and the new empty image
    # (mkhdf 20: zeros at its start, the rest as the card had it: zeros on the test card)
    after_hdf = bytearray(hdf)
    after_hdf[2000 * SECTOR:2002 * SECTOR] = hdf[500 * SECTOR:502 * SECTOR]
    open(os.path.join(d, 'after.hdf'), 'wb').write(bytes(after_hdf))
    open(os.path.join(d, 'new.hdf'), 'wb').write(bytes(20 * 1024 * 1024))
    adf = adf_data()
    open(os.path.join(tree, 'KICK.ROM'), 'wb').write(kick_data())
    open(os.path.join(tree, 'TEST.ADF'), 'wb').write(adf)
    open(os.path.join(d, 'ref.adf'), 'wb').write(adf)
    # track 3 with new data, sectors in the order 5..10, 0..4 (a write starts anywhere), then a gap
    new = bytes(((i * 31) ^ 0x5A) & 255 for i in range(SECTORS * SECTOR))
    mfm = b''
    for sec in list(range(5, SECTORS)) + list(range(0, 5)):
        mfm += encode_sector(WRITE_TRACK, sec, new[sec * SECTOR:(sec + 1) * SECTOR])
    mfm += bytes([0xAA]) * 700
    open(os.path.join(d, 'write.mfm'), 'wb').write(mfm)
    after = bytearray(adf)
    after[WRITE_TRACK * SECTORS * SECTOR:(WRITE_TRACK + 1) * SECTORS * SECTOR] = new
    open(os.path.join(d, 'after.adf'), 'wb').write(bytes(after))


def check(d):
    adf = open(os.path.join(d, 'ref.adf'), 'rb').read()
    bad = 0
    for t in TRACKS:
        mfm = open(os.path.join(d, 'track%03d.mfm' % t), 'rb').read()
        found, errors = decode_track(mfm)
        for e in errors[:5]:
            print('ERROR track %d: %s' % (t, e))
        bad += len(errors)
        for sec in range(SECTORS):
            if sec not in found:
                print('ERROR track %d: sector %d missing' % (t, sec))
                bad += 1
                continue
            trk, data = found[sec]
            want = adf[(t * SECTORS + sec) * SECTOR:(t * SECTORS + sec + 1) * SECTOR]
            if trk != t or data != want:
                print('ERROR track %d sector %d: header track %d, data %s' % (t, sec, trk, 'ok' if data == want else 'wrong'))
                bad += 1
        print('track %d: %d sectors decoded, %d errors' % (t, len(found), len(errors)))
    print('MFM check: %s' % ('PASS' if bad == 0 else 'FAIL'))
    return 0 if bad == 0 else 1


if __name__ == '__main__':
    if sys.argv[1] == 'gen':
        gen(sys.argv[2])
    else:
        sys.exit(check(sys.argv[2]))
