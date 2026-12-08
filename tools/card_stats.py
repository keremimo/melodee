#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Read the card kits' ring counters (editor command 95) over MIDI: tools/card_stats.py [--port P] [--reset]."""
import argparse
import json
import time
import mido

HEADER = [0x7D, 0x46, 0x4C, 95]
FIELDS = ('gap_max_us', 'services', 'service_us', 'underruns', 'opens', 'read_fails', 'reclaims', 'kb_read',
          'no_ram', 'rings_now', 'open_max_us', 'read_max_us',
          'spi_khz', 'dma', 'crc_errors', 'retries', 'baud_step', 'last_file_bytes', 'last_from_slice', 'last_slices_given', 'rings_shrunk', 'streamed_blocks', 'stream_switches', 'stream_busy', 'irq_count', 'irq_blocks', 'irq_runs', 'irq_runs_bad', 'irq_stale', 'gap_stages')

parser = argparse.ArgumentParser()
parser.add_argument('--port', default='Melodee')
parser.add_argument('--reset', action='store_true', help='reset the longest wait after reading it')
parser.add_argument('--log', action='store_true', help='the last dropouts: what the card side looked like then')
args = parser.parse_args()
name_in = next(p for p in mido.get_input_names() if args.port in p)
name_out = next(p for p in mido.get_output_names() if args.port in p)
with mido.open_input(name_in) as i, mido.open_output(name_out) as o:
    time.sleep(.2)
    o.send(mido.Message('sysex', data=HEADER + ([2] if args.log else [1] if args.reset else [])))
    end = time.monotonic() + 3
    while time.monotonic() < end:
        for m in i.iter_pending():
            if m.type == 'sysex' and list(m.data[:4]) == HEADER:
                d = m.data[4:]
                n = d[1]
                v = [sum(d[2 + k * 5 + j] << (7 * j) for j in range(5)) for k in range(n)]
                if args.log:
                    for i in range(0, len(v), 5):
                        t, ch, a, b, c = v[i:i + 5]
                        print(json.dumps({'at_ms': t, 'causes': {'pad_mid': ch & 15, 'key_mid': ch >> 4 & 15, 'dry': ch >> 8 & 15,
                                          'pad_head': ch >> 16 & 15, 'key_head': ch >> 20 & 15, 'first_wait': ch >> 24 & 15},
                                          'since_service_ms': a & 0xFFFF, 'stage': a >> 16 & 255, 'rings': a >> 24,
                                          'ring': (b & 15) - 1, 'ring_slices_ahead': b >> 4 & 0xFFF, 'file_all_in': b >> 16 & 1,
                                          'mid_stream': b >> 17 & 1, 'answered': b >> 18 & 1, 'hit_samples_left': (b >> 20) * 16,
                                          'ring_fed_ms_ago': c >> 16 & 255, 'stream_ring': (c >> 24 & 15) - 1, 'ring_streams': c >> 28 & 1,
                                          'fails_since': c & 255, 'busy_since': c >> 8 & 255}))
                    raise SystemExit(0)
                out = dict(zip(FIELDS, v))
                u = out['underruns']                      # (drum_real.c: a nibble per cause, they wrap at 15)
                out['underruns'] = {'pad_mid': u & 15, 'key_mid': u >> 4 & 15, 'dry': u >> 8 & 15,
                                    'pad_head': u >> 16 & 15, 'key_head': u >> 20 & 15, 'first_wait': u >> 24 & 15}
                out['slots_unwritten'] = out['irq_stale'] >> 16; out['irq_stale'] &= 0xFFFF
                if 'gap_stages' in out:
                    out['gap_audio_pct'] = (out['gap_stages'] >> 16) * 100 // 256   # (the audio's share when the longest wait ended)
                    out['gap_stages'] = '%d -> %d' % (out['gap_stages'] >> 8 & 255, out['gap_stages'] & 255)
                print(json.dumps(out))
                raise SystemExit(0)
        time.sleep(.005)
raise SystemExit('no reply (a build with card kits answers editor command 95)')
