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
args = parser.parse_args()
name_in = next(p for p in mido.get_input_names() if args.port in p)
name_out = next(p for p in mido.get_output_names() if args.port in p)
with mido.open_input(name_in) as i, mido.open_output(name_out) as o:
    time.sleep(.2)
    o.send(mido.Message('sysex', data=HEADER + ([1] if args.reset else [])))
    end = time.monotonic() + 3
    while time.monotonic() < end:
        for m in i.iter_pending():
            if m.type == 'sysex' and list(m.data[:4]) == HEADER:
                d = m.data[4:]
                n = d[1]
                v = [sum(d[2 + k * 5 + j] << (7 * j) for j in range(5)) for k in range(n)]
                out = dict(zip(FIELDS, v))
                u = out['underruns']                      # (drum_real.c: a nibble per cause, they wrap at 15)
                out['underruns'] = {'pad_mid': u & 15, 'key_mid': u >> 4 & 15, 'dry': u >> 8 & 15,
                                    'pad_head': u >> 16 & 15, 'key_head': u >> 20 & 15, 'first_wait': u >> 24 & 15}
                if 'gap_stages' in out: out['gap_stages'] = '%d -> %d' % (out['gap_stages'] >> 8, out['gap_stages'] & 255)
                print(json.dumps(out))
                raise SystemExit(0)
        time.sleep(.005)
raise SystemExit('no reply (a build with card kits answers editor command 95)')
