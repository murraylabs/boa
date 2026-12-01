"""BOA 0.58b arithmetic decoder primitives reconstructed from x86 code.

Origins: 0xa258 init, 0xa2e8 target, 0xa338 update.
This is not the probability model or a complete BOA decompressor.
"""
class RangeDecoder:
    def __init__(self, data: bytes):
        self.data = data
        self.position = 0
        self.bit_index = 7
        self.current_byte = self._byte()
        self.range = 0x10000
        self.code = 0
        self.steps = 0
        for _ in range(16):
            self.code = (self.code << 1) | self._bit()

    def _byte(self):
        if self.position >= len(self.data):
            # Original fgetc returns -1, giving one bits after EOF. Preserve
            # this for oracle equivalence; full archive decoding must check CRC.
            return 0xffffffff
        value = self.data[self.position]
        self.position += 1
        return value

    def _bit(self):
        bit = (self.current_byte >> self.bit_index) & 1
        self.bit_index -= 1
        if self.bit_index < 0:
            self.current_byte = self._byte()
            self.bit_index = 7
        return bit

    def target(self, total):
        if not 1 <= total <= 0x4000:
            raise ValueError('invalid arithmetic total')
        return ((self.code + 1) * total - 1) // self.range

    def update(self, low, high, total):
        if not 0 <= low < high <= total <= 0x4000:
            raise ValueError('invalid arithmetic interval')
        offset = low * self.range // total
        code = self.code - offset
        width = high * self.range // total - offset
        if width <= 0:
            raise ValueError('zero-width arithmetic interval')
        self.steps += 1
        while width <= 0x8000:
            width *= 2
            code = code * 2 + self._bit()
        self.range = width
        self.code = code & 0xffff
