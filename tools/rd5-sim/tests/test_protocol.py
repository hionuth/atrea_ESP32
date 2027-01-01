# SPDX-License-Identifier: Apache-2.0
import struct

import pytest

from rd5_sim.protocol import (
    ExceptionCode,
    FramingError,
    ModbusError,
    build_adu,
    handle_pdu,
    pack_bits,
    parse_mbap,
)


class EchoDevice:
    def __init__(self) -> None:
        self.writes: list[tuple[str, int, object]] = []

    def read_coils(self, address, count):
        return [i % 2 == 0 for i in range(count)]

    read_discrete_inputs = read_coils

    def read_holding_registers(self, address, count):
        return [address + i for i in range(count)]

    read_input_registers = read_holding_registers

    def write_coil(self, address, value):
        self.writes.append(("C", address, value))

    def write_register(self, address, value):
        if value == 0xDEAD:
            raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE)
        self.writes.append(("H", address, value))

    def write_registers(self, address, values):
        self.writes.append(("H*", address, values))


def test_parse_and_build_mbap_roundtrip():
    adu = build_adu(0x1234, 1, bytes([3, 0x29, 0xCC, 0, 1]))
    assert parse_mbap(adu[:7]) == (0x1234, 1, 5)


@pytest.mark.parametrize(
    "header",
    [struct.pack(">HHHB", 1, 1, 6, 1), struct.pack(">HHHB", 1, 0, 1, 1), b"\x00\x01"],
)
def test_parse_mbap_rejects_bad_headers(header):
    with pytest.raises(FramingError):
        parse_mbap(header)


def test_pack_bits_lsb_first():
    assert pack_bits([True, False, True] + [False] * 5 + [True]) == b"\x05\x01"


def test_read_holding_registers():
    resp = handle_pdu(EchoDevice(), struct.pack(">BHH", 3, 10700, 3))
    assert resp == bytes([3, 6]) + struct.pack(">3H", 10700, 10701, 10702)


def test_read_discrete_inputs():
    assert handle_pdu(EchoDevice(), struct.pack(">BHH", 2, 11100, 9)) == bytes([2, 2, 0x55, 0x01])


def test_write_single_register_echoes_request():
    dev = EchoDevice()
    req = struct.pack(">BHH", 6, 10708, 60)
    assert handle_pdu(dev, req) == req
    assert dev.writes == [("H", 10708, 60)]


def test_write_multiple_registers():
    dev = EchoDevice()
    req = struct.pack(">BHHB2H", 0x10, 10700, 2, 4, 0, 0)
    assert handle_pdu(dev, req) == struct.pack(">BHH", 0x10, 10700, 2)
    assert dev.writes == [("H*", 10700, [0, 0])]


def test_write_coil_values():
    dev = EchoDevice()
    assert handle_pdu(dev, struct.pack(">BHH", 5, 10007, 0xFF00))[0] == 5
    assert handle_pdu(dev, struct.pack(">BHH", 5, 10007, 0x1234)) == bytes([0x85, 3])


@pytest.mark.parametrize(
    ("pdu", "expected"),
    [
        (bytes([0x2B, 0x0E, 1, 0]), bytes([0xAB, 1])),  # unsupported function
        (struct.pack(">BHH", 3, 10700, 0), bytes([0x83, 3])),  # zero count
        (struct.pack(">BHH", 3, 10700, 126), bytes([0x83, 3])),  # too many registers
        (bytes([3, 0x29]), bytes([0x83, 3])),  # truncated
        (struct.pack(">BHHB2H", 0x10, 10700, 2, 3, 0, 0), bytes([0x90, 3])),  # bad byte count
        (struct.pack(">BHH", 6, 10708, 0xDEAD), bytes([0x86, 3])),  # device exception
    ],
)
def test_exception_responses(pdu, expected):
    assert handle_pdu(EchoDevice(), pdu) == expected
