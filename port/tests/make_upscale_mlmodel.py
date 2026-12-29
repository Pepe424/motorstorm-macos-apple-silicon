#!/usr/bin/env python3
"""Write a nearest-neighbour RGB upscaler as a Core ML .mlmodel, without coremltools.

usage: make_upscale_mlmodel.py OUT SCALE TILE image|array
Field numbers: Model.proto, FeatureTypes.proto and NeuralNetwork.proto of the Core ML format.
"""
import sys


def varint(v):
    out = bytearray()
    while v > 0x7F:
        out.append(v & 0x7F | 0x80)
        v >>= 7
    return bytes(out + bytes([v]))


def number(field, v):
    return varint(field << 3) + varint(v)


def message(field, *parts):
    data = b''.join(p.encode() if isinstance(p, str) else p for p in parts)
    return varint(field << 3 | 2) + varint(len(data)) + data


def feature(field, name, side, kind):
    if kind == 'image':
        shape = message(4, number(1, side), number(2, side), number(3, 20))        # RGB
    else:
        dims = b''.join(varint(d) for d in (1, 3, side, side))
        shape = message(5, message(1, dims), number(2, 65568))                     # float32
    return message(field, message(1, name), message(3, shape))


out, scale, tile, kind = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
description = message(2, feature(1, 'in', tile, kind), feature(10, 'out', tile * scale, kind))
layer = message(1, message(1, 'up'), message(2, 'in'), message(3, 'out'),
                message(210, message(1, varint(scale) * 2), number(5, 0)))         # upsample, NN
# Version 4 with exact array shapes keeps [1,3,H,W]; images are 4-D either way.
network = message(500, layer, number(5, 1), number(6, 1))
with open(out, 'wb') as f:
    f.write(number(1, 4) + description + network)
