#!/usr/bin/env python3
"""RDR1 (2024 PC port) audio reader: AWC wave banks + rage audio metadata (sounds.dat / game.dat), decoder to WAV.
Read-only; reads the game's audio_d11generic.rpf through ../rpf6/rpf6.py.

Archive layout (audio_d11generic.rpf, plain files, not compressed):
  audio/d11generic/sfx/<folder>/<bank>.awc   wave banks / streams, bank name in the metadata = "<FOLDER>\\<BANK>"
  audio/d11generic/config/sounds.dat         sound objects (== sounds.dat20), dlc*_sounds.dat for DLC
  audio/d11generic/config/game.dat           game objects (== game.dat46), e.g. WEAPONS_REVOLVER_CATTLEMAN

AWC ("ADAT", little-endian, version 1, flags 0xFF03 = chunk-index table present):
  u32 'ADAT', u16 version, u16 flags, u32 stream_count, u32 data_offset
  u16 chunk_index[stream_count]                      (flags & 1)
  u32 stream_info[stream_count]                      id = info & 0x1FFFFFFF, chunk_count = info >> 29
  u64 chunk[...] per stream, in order                type = v >> 56, size = (v >> 28) & 0x0FFFFFFF, offset = v & 0x0FFFFFFF
  chunk types: 0x55 data, 0xFA format, 0x48 streamformat, 0xA3 seektable, 0xBD markers, 0x81 (speech only, unknown)
  0xFA format (20 bytes): u32 samples, i32 loop_point, u16 rate, i16 headroom (mB), u16 loop_begin, u16 loop_end,
                          u16 play_end, u8 play_begin, u8 codec
  Banks (all sfx/weapons/static/...): codec 17; the data chunk is a complete RIFF/WAVE file, format tag 2
      (Microsoft ADPCM, 4 bit, block_align 70 mono, 128 samples per block). Decoded here (pure Python).
  Streams (weather/cutscene/music; 0x48 + 0xA3 + 0x55, stream 0 = container): codec 13 = Opus (D11 framing).
      0x48 streamformat: u32 block_count, u32 block_size (0x40000), u32 channels,
                         per channel {u32 id, u32 samples, i16 headroom, u16 rate, u8 codec, pad[3]}
      each block: per channel {u32 first_packet (approx., see d11_packets), u32 packet_count, u32 0, u32 samples},
                  per channel 0x70 bytes {"D11A", u16 packet_size (80), u16 frame (960), u8 ch (1), u8 1,
                  u16 rate (48000), "D11E", 0x77 fill}, then fixed-size packets, contiguous per channel,
                  0x97 fill to block end. Packets = Opus CELT 20 ms mono CBR 32 kbps (TOC 0xF8/0xD8/0xB8 = FB/SWB/WB).
      Decoded here by wrapping each channel in Ogg Opus and running ffmpeg (env FFMPEG).
  Stream id = joaat(wave name) & 0x1FFFFFFF.

Metadata .dat (sounds.dat v20, game.dat v46):
  u32 version, u32 data_size, data[data_size]
  u32 bank_table_size (bytes after this field), u32 bank_count, u32 bank_name_offset[bank_count], NUL strings
  u32 object_count, u32 index_size, {u8 len, char name[len], u32 offset (into data), u32 size}[object_count]
  Object: u8 type, u24 name offset, u32 tristate flags, u16 ?, u16 field mask, ... (fields not fully decoded);
  references to other objects = joaat(OBJECT_NAME). SimpleSound (type 12) ends with
  u32 joaat(bank path with '/', e.g. "weapons/base_pistol_revolver_cattleman"), u32 joaat(wave name).

Usage:
  rdr1audio.py find   SUBSTR...                 sound / game objects whose name contains SUBSTR
  rdr1audio.py tree   NAME...                   sound object tree with the waves it plays
  rdr1audio.py game   NAME...                   a game object (e.g. WEAPONS_REVOLVER_CATTLEMAN) and the sounds it names
  rdr1audio.py banks  [SUBSTR]                  AWC banks with stream counts
  rdr1audio.py bankwav BANK OUTDIR [WAVEID...]  decode a bank (e.g. "weapons\\base_pistol_revolver_cattleman") to WAV
  rdr1audio.py soundwav NAME OUTDIR             decode every wave under a sound object to WAV
  rdr1audio.py streamwav PATH OUTDIR            decode a streamed AWC (e.g. "weather/thunder_clap_01") to WAV
"""
import os
import struct
import subprocess
import sys
import wave as wavmod

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'rpf6'))
from rpf6 import RPF6, joaat  # noqa: E402

GAME_DIR = os.environ.get('RDR1_DIR', r'C:\Games\Red Dead Redemption')
AUDIO_RPF = os.path.join(GAME_DIR, 'game', 'audio_d11generic.rpf')
ROOT = 'audio/d11generic/'
FFMPEG = os.environ.get('FFMPEG', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '.venv', 'Lib',
                     'site-packages', 'imageio_ffmpeg', 'binaries', 'ffmpeg-win-x86_64-v7.1.exe'))
SOUND_FILES = ['sounds.dat', 'dlc1_sounds.dat', 'dlc3_mode_sounds.dat', 'dlc3_zombie_sounds.dat', 'dlc5_sounds.dat',
               'dlc6_sounds.dat', 'dlc_free_sounds.dat']
GAME_FILES = ['game.dat', 'dlc3_mode_game.dat', 'dlc3_zombie_game.dat', 'dlc5_game.dat', 'dlc6_game.dat',
              'dlc_free_game.dat']

SOUND_TYPES = {1: 'Looping', 2: 'Envelope', 3: 'TwinLoop', 4: 'Speech', 5: 'OnStop', 6: 'Wrapper', 7: 'Sequential',
               8: 'Streaming', 9: 'RetriggeredOverlapped', 10: 'Crossfade', 11: 'CollapsingStereo', 12: 'Simple',
               13: 'Multitrack', 14: 'Randomized', 16: 'DynamicEntity', 17: 'SequentialOverlap', 18: 'ModularSynth',
               19: 'Granular', 20: 'Directional', 21: 'Kinetic', 24: 'VariableBlock', 25: '25', 26: 'If',
               27: 'MathOperation'}


# ---------------------------------------------------------------- metadata

class AudioDat:
    """One rage audio metadata file (sounds.dat / game.dat / ...)."""

    def __init__(self, data, label=''):
        self.label = label
        self.version, dsz = struct.unpack_from('<II', data, 0)
        self.data = data[8:8 + dsz]
        o = 8 + dsz
        tsz, n = struct.unpack_from('<II', data, o)
        offs = struct.unpack_from('<%dI' % n, data, o + 8)
        base = o + 8 + 4 * n
        self.banks = [data[base + x:data.index(b'\0', base + x)].decode('latin-1') for x in offs]
        p = o + 4 + tsz
        count = struct.unpack_from('<I', data, p)[0]
        p += 8
        self.objects = {}
        for _ in range(count):
            ln = data[p]
            name = data[p + 1:p + 1 + ln].decode('latin-1')
            p += 1 + ln
            off, size = struct.unpack_from('<II', data, p)
            p += 8
            self.objects[name] = self.data[off:off + size]


class Metadata:
    """All sound + game objects, resolved by name hash."""

    def __init__(self, arc):
        self.sounds, self.game = {}, {}
        self.src = {}
        self.bank_by_hash = {}
        for fname in SOUND_FILES + GAME_FILES:
            e = arc.entry(ROOT + 'config/' + fname)
            if e is None:
                continue
            dat = AudioDat(arc.read(e), fname)
            tgt = self.sounds if fname in SOUND_FILES else self.game
            for k, v in dat.objects.items():
                tgt.setdefault(k, v)
                self.src.setdefault(k, fname)
            for b in dat.banks:
                self.bank_by_hash[joaat(b.replace('\\', '/'))] = b
        self.by_hash = {}
        for k in list(self.sounds) + list(self.game):
            self.by_hash.setdefault(joaat(k), k)
        self._parents = None

    def obj(self, name):
        return self.sounds.get(name) if name in self.sounds else self.game.get(name)

    def refs(self, name):
        """Object names referenced from an object (any byte offset holding joaat(name) of another object)."""
        b = self.obj(name)
        out = []
        if b is None or name == 'NULL_SOUND':
            return out
        start = 8
        stop = len(b) - 3
        if b[0] == 12 and name in self.sounds:   # simple sound: last 8 bytes are bank + wave
            stop = len(b) - 8
        for i in range(start, stop):
            v = struct.unpack_from('<I', b, i)[0]
            n = self.by_hash.get(v)
            if n and n != name:
                out.append((i, n))
        return out

    def wave(self, name):
        """(bank name, wave id) for a SimpleSound, else None."""
        b = self.sounds.get(name)
        if b is None or b[0] != 12 or len(b) < 16:
            return None
        bk, wv = struct.unpack_from('<II', b, len(b) - 8)
        return self.bank_by_hash.get(bk, '0x%08X' % bk), wv & 0x1FFFFFFF

    def waves(self, name, _seen=None):
        """All (simple sound name, bank, wave id) below an object."""
        seen = _seen if _seen is not None else set()
        if name in seen:
            return []
        seen.add(name)
        w = self.wave(name)
        if w:
            return [(name, w[0], w[1])]
        out = []
        for _, r in self.refs(name):
            if r != 'NULL_SOUND':
                out += self.waves(r, seen)
        return out

    def walk(self, name, path=(), _seen=None):
        """Yield (path, simple sound, bank, wave id) below an object; path = ((name, type), ...) from the root.
        Children of a Randomized sound (type 14) are alternatives, of a Multitrack (13) play together."""
        seen = _seen if _seen is not None else set()
        b = self.obj(name)
        if b is None or name in seen or name == 'NULL_SOUND':
            return
        seen.add(name)
        here = path + ((name, b[0] if name in self.sounds else -1),)
        w = self.wave(name)
        if w:
            yield here, name, w[0], w[1]
            return
        for _, r in self.refs(name):
            yield from self.walk(r, here, seen)

    def parents(self, name):
        if self._parents is None:
            self._parents = {}
            for k in list(self.sounds) + list(self.game):
                for _, r in self.refs(k):
                    self._parents.setdefault(r, set()).add(k)
        return sorted(self._parents.get(name, ()))

    def print_tree(self, name, depth=0, seen=None, out=sys.stdout):
        seen = set() if seen is None else seen
        b = self.obj(name)
        if b is None:
            print('  ' * depth + name + ' (missing)', file=out)
            return
        w = self.wave(name)
        t = SOUND_TYPES.get(b[0], str(b[0])) if name in self.sounds else 'game%d' % b[0]
        print('  ' * depth + '%s [%s]%s' % (name, t, '  -> %s / 0x%08X' % w if w else ''), file=out)
        if name in seen or name == 'NULL_SOUND':
            return
        seen.add(name)
        for _, r in self.refs(name):
            self.print_tree(r, depth + 1, seen, out)


# ---------------------------------------------------------------- AWC

class Stream:
    __slots__ = ('id', 'chunks', 'awc')

    def chunk(self, t):
        c = self.chunks.get(t)
        if c is None:
            return None
        off, size = c
        return self.awc.data[off:off + size]

    def format(self):
        f = self.chunk(0xFA)
        if f is None or len(f) < 20:
            return None
        samples, loop, rate, headroom, lb, le, pe, pb, codec = struct.unpack_from('<IiHhHHHBB', f, 0)
        return {'samples': samples, 'loop': loop, 'rate': rate, 'headroom': headroom, 'codec': codec}


class Awc:
    def __init__(self, data, name=''):
        self.name = name
        self.data = data
        magic, ver, flags, count, doff = struct.unpack_from('<4sHHII', data, 0)
        if magic != b'ADAT':
            raise ValueError('%s: not a little-endian AWC (%r)' % (name, magic))
        off = 16 + (2 * count if flags & 1 else 0)
        infos = struct.unpack_from('<%dI' % count, data, off)
        off += 4 * count
        self.streams = {}
        self.order = []
        for info in infos:
            s = Stream()
            s.awc = self
            s.id = info & 0x1FFFFFFF
            s.chunks = {}
            for _ in range(info >> 29):
                v = struct.unpack_from('<Q', data, off)[0]
                off += 8
                s.chunks[(v >> 56) & 0xFF] = (v & 0x0FFFFFFF, (v >> 28) & 0x0FFFFFFF)
            self.streams[s.id] = s
            self.order.append(s.id)

    def decode(self, wave_id):
        """-> (rate, channels, list of int16 interleaved) for a bank wave."""
        s = self.streams[wave_id]
        riff = s.chunk(0x55)
        if riff is None:
            raise ValueError('stream 0x%08X has no data chunk' % wave_id)
        fmt = s.format() or {}
        rate, ch, pcm = decode_riff(riff)
        n = fmt.get('samples')
        if n:
            pcm = pcm[:n * ch]
        return fmt.get('rate') or rate, ch, pcm

    def d11_packets(self):
        """Streamed AWC (codec 13) -> (rate, [samples per channel], [[opus packet, ...] per channel])."""
        s = next(s for s in self.streams.values() if 0x48 in s.chunks)
        sf, data = s.chunk(0x48), s.chunk(0x55)
        nb, bs, nch = struct.unpack_from('<III', sf, 0)
        chans = [struct.unpack_from('<IIhHB', sf, 12 + 16 * c) for c in range(nch)]  # id, samples, headroom, rate, codec
        pk = [[] for _ in range(nch)]
        for b in range(nb):
            base = b * bs
            pbase = base + 16 * nch + 0x70 * nch
            first = 0
            for c in range(nch):
                # header u32 first_packet is +1 for c > 0 in full 4-channel blocks (would include the 0x97 fill);
                # packets are contiguous per channel, so use the running sum of the counts.
                count = struct.unpack_from('<I', data, base + 16 * c + 4)[0]
                h = base + 16 * nch + 0x70 * c
                if data[h:h + 4] != b'D11A':
                    raise ValueError('%s block %d ch %d: no D11A header' % (self.name, b, c))
                psize = struct.unpack_from('<H', data, h + 4)[0]
                pk[c].extend(data[pbase + (first + i) * psize:pbase + (first + i + 1) * psize] for i in range(count))
                first += count
        return chans[0][3], [x[1] for x in chans], pk

    def decode_stream(self, ffmpeg=None):
        """Streamed AWC -> (rate, channels, [int16 interleaved]); Opus decoded by ffmpeg via an Ogg wrapper."""
        rate, samples, pk = self.d11_packets()
        chans = []
        for c, packets in enumerate(pk):
            raw = subprocess.run([ffmpeg or FFMPEG, '-v', 'error', '-f', 'ogg', '-i', 'pipe:0', '-f', 's16le',
                                  '-ac', '1', '-ar', str(rate), 'pipe:1'],
                                 input=ogg_opus(packets, rate), capture_output=True, check=True).stdout
            chans.append(struct.unpack('<%dh' % (len(raw) // 2), raw[:len(raw) // 2 * 2])[:samples[c]])
        n = min(len(x) for x in chans)
        return rate, len(chans), [x[i] for i in range(n) for x in chans]


# ---------------------------------------------------------------- codecs

MSADPCM_ADAPT = (230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230)


def decode_riff(riff):
    """RIFF/WAVE (PCM 16 or Microsoft ADPCM) -> (rate, channels, [int16 interleaved])."""
    if riff[:4] != b'RIFF' or riff[8:12] != b'WAVE':
        raise ValueError('not RIFF/WAVE')
    p = 12
    fmt = data = None
    while p + 8 <= len(riff):
        cid, csz = riff[p:p + 4], struct.unpack_from('<I', riff, p + 4)[0]
        body = riff[p + 8:p + 8 + csz]
        if cid == b'fmt ':
            fmt = body
        elif cid == b'data':
            data = body
        p += 8 + csz + (csz & 1)
    tag, ch, rate, _, align, bits = struct.unpack_from('<HHIIHH', fmt, 0)
    if tag == 1 and bits == 16:
        return rate, ch, list(struct.unpack('<%dh' % (len(data) // 2), data[:len(data) // 2 * 2]))
    if tag != 2:
        raise ValueError('unsupported WAVE format tag %d' % tag)
    spb, ncoef = struct.unpack_from('<HH', fmt, 18)
    coefs = [struct.unpack_from('<hh', fmt, 22 + 4 * i) for i in range(ncoef)]
    return rate, ch, msadpcm(data, ch, align, spb, coefs)


def msadpcm(data, ch, align, spb, coefs):
    out = []
    for b in range(0, len(data) - 7 * ch + 1, align):
        blk = data[b:b + align]
        if len(blk) < 7 * ch:
            break
        pred = list(blk[0:ch])
        delta = list(struct.unpack_from('<%dh' % ch, blk, ch))
        s1 = list(struct.unpack_from('<%dh' % ch, blk, 3 * ch))
        s2 = list(struct.unpack_from('<%dh' % ch, blk, 5 * ch))
        c1 = [coefs[x][0] for x in pred]
        c2 = [coefs[x][1] for x in pred]
        frame = []
        for c in range(ch):
            frame.append(s2[c])
        for c in range(ch):
            frame.append(s1[c])
        nib = []
        for byte in blk[7 * ch:]:
            nib.append(byte >> 4)
            nib.append(byte & 15)
        n_total = min(len(nib), (spb - 2) * ch)
        for i in range(n_total):
            c = i % ch
            n = nib[i]
            pv = (s1[c] * c1[c] + s2[c] * c2[c]) >> 8
            v = pv + (n - 16 if n & 8 else n) * delta[c]
            v = -32768 if v < -32768 else 32767 if v > 32767 else v
            s2[c] = s1[c]
            s1[c] = v
            frame.append(v)
            d = (MSADPCM_ADAPT[n] * delta[c]) >> 8
            delta[c] = d if d >= 16 else 16
        out.extend(frame)
    return out


def _ogg_crc(data, table=[]):
    if not table:
        for i in range(256):
            r = i << 24
            for _ in range(8):
                r = ((r << 1) ^ 0x04C11DB7) if r & 0x80000000 else r << 1
            table.append(r & 0xFFFFFFFF)
    crc = 0
    for b in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ table[((crc >> 24) ^ b) & 0xFF]
    return crc


def ogg_opus(packets, rate, frame=960, per_page=50):
    """Mono Opus packets -> Ogg Opus file bytes (pre-skip 0)."""
    out = []

    def page(segs, granule, seq, flags):
        lace = b''
        for s in segs:
            lace += b'\xff' * (len(s) // 255) + bytes([len(s) % 255])
        hdr = struct.pack('<4sBBqIIIB', b'OggS', 0, flags, granule, 0xD11E, seq, 0, len(lace)) + lace
        body = b''.join(segs)
        crc = _ogg_crc(hdr + body)
        out.append(hdr[:22] + struct.pack('<I', crc) + hdr[26:] + body)

    page([b'OpusHead' + struct.pack('<BBHIhB', 1, 1, 0, rate, 0, 0)], 0, 0, 2)
    page([b'OpusTags' + struct.pack('<I', 3) + b'd11' + struct.pack('<I', 0)], 0, 1, 0)
    seq = 2
    for i in range(0, len(packets), per_page):
        segs = packets[i:i + per_page]
        last = i + per_page >= len(packets)
        page(segs, (i + len(segs)) * frame, seq, 4 if last else 0)
        seq += 1
    return b''.join(out)


def write_wav(path, rate, ch, pcm):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with wavmod.open(path, 'wb') as w:
        w.setnchannels(ch)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(struct.pack('<%dh' % len(pcm), *pcm))


# ---------------------------------------------------------------- archive

class AudioArchive:
    def __init__(self, path=AUDIO_RPF):
        self.rpf = RPF6(path)
        self.by_path = {e.path.lower(): e for e in self.rpf.files()}
        self._awc = {}
        self._meta = None

    def entry(self, path):
        return self.by_path.get(path.lower())

    def read(self, e):
        return self.rpf.read(e)

    @staticmethod
    def bank_path(bank):
        """metadata bank name "WEAPONS\\BASE_X" -> archive path of the .awc"""
        return ROOT + 'sfx/' + bank.replace('\\', '/').lower() + '.awc'

    def awc(self, bank):
        p = self.bank_path(bank)
        if p not in self._awc:
            e = self.entry(p)
            self._awc[p] = Awc(self.read(e), bank) if e else None
        return self._awc[p]

    def meta(self):
        if self._meta is None:
            self._meta = Metadata(self)
        return self._meta

    def banks(self):
        return sorted(p for p in self.by_path if p.endswith('.awc'))


def safe(s):
    return ''.join(c if c.isalnum() or c in '-_.' else '_' for c in s)


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 1
    cmd, args = argv[1], argv[2:]
    arc = AudioArchive()
    if cmd == 'find':
        m = arc.meta()
        for k in sorted(set(m.sounds) | set(m.game)):
            if any(a.lower() in k.lower() for a in args):
                b = m.obj(k)
                print('%-60s %-12s %s %s' % (k, m.src[k], SOUND_TYPES.get(b[0], b[0]) if k in m.sounds else 'game%d' % b[0],
                                             '-> %s / 0x%08X' % m.wave(k) if m.wave(k) else ''))
    elif cmd == 'tree':
        m = arc.meta()
        for n in args:
            m.print_tree(n)
    elif cmd == 'game':
        m = arc.meta()
        for n in args:
            b = m.game.get(n)
            print('== %s (%s, type %d, %d bytes)' % (n, m.src.get(n), b[0], len(b)))
            for off, r in m.refs(n):
                print('  @%-3d %s' % (off, r))
    elif cmd == 'banks':
        for p in arc.banks():
            if args and not any(a.lower() in p for a in args):
                continue
            a = Awc(arc.read(arc.entry(p)), p)
            print('%-80s %5d streams' % (p, len(a.streams)))
    elif cmd == 'bankwav':
        bank, out = args[0], args[1]
        a = arc.awc(bank)
        ids = [int(x, 16) for x in args[2:]] or a.order
        for i in ids:
            if a.streams[i].chunk(0x55) is None:
                continue
            rate, ch, pcm = a.decode(i)
            dst = os.path.join(out, safe(bank.replace('\\', '_')) + '_%08X.wav' % i)
            write_wav(dst, rate, ch, pcm)
            print(dst, rate, ch, len(pcm) // ch)
    elif cmd == 'soundwav':
        m = arc.meta()
        name, out = args[0], args[1]
        for sname, bank, wid in m.waves(name):
            a = arc.awc(bank)
            if a is None or wid not in a.streams:
                print('MISSING %s %s 0x%08X' % (sname, bank, wid))
                continue
            rate, ch, pcm = a.decode(wid)
            dst = os.path.join(out, safe(sname) + '.wav')
            write_wav(dst, rate, ch, pcm)
            print('%s <- %s / 0x%08X (%d Hz, %.3f s)' % (dst, bank, wid, rate, len(pcm) / ch / rate))
    elif cmd == 'streamwav':
        name, out = args[0], args[1]
        p = arc.bank_path(name)
        a = Awc(arc.read(arc.entry(p)), p)
        rate, ch, pcm = a.decode_stream()
        dst = os.path.join(out, safe(os.path.basename(p)[:-4]) + '.wav')
        write_wav(dst, rate, ch, pcm)
        print('%s <- %s (%d Hz, %d ch, %.3f s)' % (dst, p, rate, ch, len(pcm) / ch / rate))
    else:
        print(__doc__)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
