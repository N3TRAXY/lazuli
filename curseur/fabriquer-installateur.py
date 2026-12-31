#!/usr/bin/env python3
"""Refait Lazuli-Setup.exe à partir d'un installateur publié, en ne changeant que son contenu (app-64.7z) et son numéro de version.
Toute la logique de l'installateur d'origine (raccourcis, tâches admin, désinstallation) est gardée telle quelle.
usage : fabriquer-installateur.py ancien.exe app-64.7z nouveau.exe 1.17.2 1.18.0      (versions de même longueur)"""
import sys, struct, zlib
old, arc, out, v0, v1 = sys.argv[1:6]
assert len(v0) == len(v1), 'versions de longueurs différentes'
d = open(old, 'rb').read(); new = open(arc, 'rb').read()
fh = d.index(b'\xef\xbe\xad\xdeNullsoftInst') - 4
flags, sig = struct.unpack_from('<II', d, fh); hlen, total = struct.unpack_from('<ii', d, fh + 20)
assert not flags & 4, 'installateur sans somme de contrôle'
end = fh + total - 4  # total compte l'en-tête et la CRC finale
assert struct.unpack_from('<I', d, end)[0] == zlib.crc32(d[512:end]), 'CRC de départ inattendue'
p = fh + 28; n = struct.unpack_from('<I', d, p)[0]; assert n >> 31, 'en-tête non compressé'; n &= 0x7fffffff
head = zlib.decompressobj(-15).decompress(d[p + 4:p + 4 + n]); assert len(head) == hlen
a, b = v0.encode('utf-16le'), v1.encode('utf-16le'); print('version dans la logique :', head.count(a), 'fois'); assert head.count(a)
c = zlib.compressobj(9, zlib.DEFLATED, -15, 9); h2 = c.compress(head.replace(a, b)) + c.flush()
data = bytearray(d[p + 4 + n:end])
i = data.index(b"7z\xbc\xaf\x27\x1c"); size = struct.unpack_from('<I', data, i - 4)[0]
assert not size >> 31 and i + size <= len(data)
assert len(new) <= size, f'archive trop grosse : {len(new)} > {size}'
# même place dans le fichier : la suite ne bouge pas, donc aucune adresse à recalculer ; le reste est mis à zéro
struct.pack_into('<I', data, i - 4, len(new)); data[i:i + size] = new + bytes(size - len(new))
stub = bytearray(d[:fh + 28]).replace(a, b)
struct.pack_into('<i', stub, fh + 24, 28 + 4 + len(h2) + len(data) + 4)
r = bytes(stub) + struct.pack('<I', len(h2) | 0x80000000) + h2 + bytes(data)
r += struct.pack('<I', zlib.crc32(r[512:])) + d[end + 4:]
open(out, 'wb').write(r); print('ok', len(d), '->', len(r))
