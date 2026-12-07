"""Fixed-point quantity conversion shared by workload and verification."""


def qty_scaled(value):
    """接口/数据库返回的数量统一为 ×10000 的字符串或整数，转成定点整数。"""
    text = str(value).strip()
    sign = -1 if text.startswith("-") else 1
    text = text.lstrip("+-")
    whole, _, fraction = text.partition(".")
    fraction = (fraction + "0000")[:4]
    return sign * (int(whole or 0) * 10000 + int(fraction or 0))


def qty_text(value):
    scaled = qty_scaled(value)
    sign = "-" if scaled < 0 else ""
    scaled = abs(scaled)
    whole, fraction = divmod(scaled, 10000)
    tail = f"{fraction:04d}".rstrip("0")
    return f"{sign}{whole}" + (f".{tail}" if tail else "")
