"""RFC 8032 Ed25519 签名与验签（纯标准库，固定向量见两个 selftest）。"""

from __future__ import annotations

import hashlib
from typing import Tuple

_P = 2 ** 255 - 19
_L = 2 ** 252 + 27742317777372353535851937790883648493
_INV_P = pow(2, _P - 2, _P)


def _inv(x: int) -> int:
    return pow(x, _P - 2, _P)


_D = -121665 * _inv(121666) % _P
_I = pow(2, (_P - 1) // 4, _P)


def _xrecover(y: int) -> int:
    xx = (y * y - 1) * _inv(_D * y * y + 1)
    x = pow(xx, (_P + 3) // 8, _P)
    if (x * x - xx) % _P != 0:
        x = (x * _I) % _P
    if x % 2 != 0:
        x = _P - x
    return x


_By = 4 * _inv(5) % _P
_Bx = _xrecover(_By)
_B = (_Bx % _P, _By % _P, 1, (_Bx * _By) % _P)
_IDENT = (0, 1, 1, 0)


def _add(p1, p2):
    x1, y1, z1, t1 = p1
    x2, y2, z2, t2 = p2
    a = (y1 - x1) * (y2 - x2) % _P
    b = (y1 + x1) * (y2 + x2) % _P
    c = 2 * t1 * t2 * _D % _P
    d = 2 * z1 * z2 % _P
    e = b - a
    f = d - c
    g = d + c
    h = b + a
    return (e * f % _P, g * h % _P, f * g % _P, e * h % _P)


def _mult(point, exponent: int):
    result = _IDENT
    while exponent > 0:
        if exponent & 1:
            result = _add(result, point)
        point = _add(point, point)
        exponent >>= 1
    return result


def _compress(point) -> bytes:
    x, y, z, _ = point
    zi = _inv(z)
    x = x * zi % _P
    y = y * zi % _P
    return int.to_bytes(y | ((x & 1) << 255), 32, "little")


def _decompress(data: bytes):
    if len(data) != 32:
        return None
    y = int.from_bytes(data, "little")
    sign = y >> 255
    y &= (1 << 255) - 1
    if y >= _P:
        return None
    xx = (y * y - 1) * _inv(_D * y * y + 1) % _P
    x = pow(xx, (_P + 3) // 8, _P)
    if (x * x - xx) % _P != 0:
        x = (x * _I) % _P
    if (x * x - xx) % _P != 0:
        return None
    if (x & 1) != sign:
        x = _P - x
    return (x, y, 1, x * y % _P)


def _secret_expand(seed: bytes) -> Tuple[int, bytes]:
    if len(seed) != 32:
        from .errors import manifest_die

        manifest_die("Ed25519 种子必须是 32 字节")
    digest = hashlib.sha512(seed).digest()
    scalar = int.from_bytes(digest[:32], "little")
    scalar &= (1 << 254) - 8
    scalar |= 1 << 254
    return scalar, digest[32:]


def ed25519_pubkey(seed: bytes) -> bytes:
    scalar, _ = _secret_expand(seed)
    return _compress(_mult(_B, scalar))


def ed25519_sign(seed: bytes, msg: bytes) -> bytes:
    scalar, prefix = _secret_expand(seed)
    pub = _compress(_mult(_B, scalar))
    nonce = int.from_bytes(
        hashlib.sha512(prefix + msg).digest(), "little") % _L
    r_point = _compress(_mult(_B, nonce))
    challenge = int.from_bytes(
        hashlib.sha512(r_point + pub + msg).digest(), "little") % _L
    s = (nonce + challenge * scalar) % _L
    return r_point + int.to_bytes(s, 32, "little")


def ed25519_verify(pub: bytes, msg: bytes, sig: bytes) -> bool:
    if len(pub) != 32 or len(sig) != 64:
        return False
    a_point = _decompress(pub)
    if a_point is None:
        return False
    r_point = _decompress(sig[:32])
    if r_point is None:
        return False
    s = int.from_bytes(sig[32:], "little")
    if s >= _L:
        return False
    challenge = int.from_bytes(
        hashlib.sha512(sig[:32] + pub + msg).digest(), "little"
    ) % _L
    left = _mult(_B, s)
    right = _add(r_point, _mult(a_point, challenge))
    return _compress(left) == _compress(right)
