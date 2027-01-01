# SPDX-License-Identifier: Apache-2.0
"""Minimal Modbus TCP server-side protocol: MBAP framing and PDU dispatch."""

from __future__ import annotations

import struct
from enum import IntEnum
from typing import Protocol

MBAP_HEADER_LEN = 7
MAX_PDU_LEN = 253

FC_READ_COILS = 0x01
FC_READ_DISCRETE_INPUTS = 0x02
FC_READ_HOLDING_REGISTERS = 0x03
FC_READ_INPUT_REGISTERS = 0x04
FC_WRITE_SINGLE_COIL = 0x05
FC_WRITE_SINGLE_REGISTER = 0x06
FC_WRITE_MULTIPLE_REGISTERS = 0x10


class ExceptionCode(IntEnum):
    ILLEGAL_FUNCTION = 0x01
    ILLEGAL_DATA_ADDRESS = 0x02
    ILLEGAL_DATA_VALUE = 0x03
    SERVER_DEVICE_FAILURE = 0x04
    SERVER_DEVICE_BUSY = 0x06


class ModbusError(Exception):
    """Raised by a device to answer with a Modbus exception response."""

    def __init__(self, code: ExceptionCode, reason: str = "") -> None:
        super().__init__(f"{code.name}: {reason}" if reason else code.name)
        self.code = code
        self.reason = reason


class Device(Protocol):
    def read_coils(self, address: int, count: int) -> list[bool]: ...
    def read_discrete_inputs(self, address: int, count: int) -> list[bool]: ...
    def read_holding_registers(self, address: int, count: int) -> list[int]: ...
    def read_input_registers(self, address: int, count: int) -> list[int]: ...
    def write_coil(self, address: int, value: bool) -> None: ...
    def write_register(self, address: int, value: int) -> None: ...
    def write_registers(self, address: int, values: list[int]) -> None: ...


class FramingError(Exception):
    """The MBAP header is invalid; the connection should be closed."""


def parse_mbap(header: bytes) -> tuple[int, int, int]:
    """Returns (transaction_id, unit_id, pdu_length) or raises FramingError."""
    if len(header) != MBAP_HEADER_LEN:
        raise FramingError("short MBAP header")
    transaction_id, protocol_id, length, unit_id = struct.unpack(">HHHB", header)
    if protocol_id != 0:
        raise FramingError(f"protocol id {protocol_id} is not Modbus")
    pdu_length = length - 1
    if not 1 <= pdu_length <= MAX_PDU_LEN:
        raise FramingError(f"invalid length field {length}")
    return transaction_id, unit_id, pdu_length


def build_adu(transaction_id: int, unit_id: int, pdu: bytes) -> bytes:
    return struct.pack(">HHHB", transaction_id, 0, len(pdu) + 1, unit_id) + pdu


def pack_bits(bits: list[bool]) -> bytes:
    out = bytearray((len(bits) + 7) // 8)
    for i, bit in enumerate(bits):
        if bit:
            out[i // 8] |= 1 << (i % 8)
    return bytes(out)


def _unpack(fmt: str, pdu: bytes) -> tuple[int, ...]:
    if len(pdu) != struct.calcsize(fmt):
        raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, "malformed request length")
    return struct.unpack(fmt, pdu)


def handle_pdu(device: Device, pdu: bytes) -> bytes:
    """Dispatches one request PDU and returns the response PDU (normal or exception)."""
    function = pdu[0]
    body = pdu[1:]
    try:
        if function in (FC_READ_COILS, FC_READ_DISCRETE_INPUTS):
            address, count = _unpack(">HH", body)
            if not 1 <= count <= 2000:
                raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, "bit count out of range")
            read = device.read_coils if function == FC_READ_COILS else device.read_discrete_inputs
            data = pack_bits(read(address, count))
            return bytes([function, len(data)]) + data
        if function in (FC_READ_HOLDING_REGISTERS, FC_READ_INPUT_REGISTERS):
            address, count = _unpack(">HH", body)
            if not 1 <= count <= 125:
                raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, "register count out of range")
            read = (
                device.read_holding_registers
                if function == FC_READ_HOLDING_REGISTERS
                else device.read_input_registers
            )
            values = read(address, count)
            return bytes([function, 2 * count]) + struct.pack(f">{count}H", *values)
        if function == FC_WRITE_SINGLE_COIL:
            address, value = _unpack(">HH", body)
            if value not in (0x0000, 0xFF00):
                raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, "coil value must be 0 or FF00")
            device.write_coil(address, value == 0xFF00)
            return pdu
        if function == FC_WRITE_SINGLE_REGISTER:
            address, value = _unpack(">HH", body)
            device.write_register(address, value)
            return pdu
        if function == FC_WRITE_MULTIPLE_REGISTERS:
            if len(body) < 5:
                raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, "malformed request length")
            address, count, byte_count = struct.unpack(">HHB", body[:5])
            if not 1 <= count <= 123 or byte_count != 2 * count or len(body) != 5 + byte_count:
                raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, "inconsistent register count")
            values = list(struct.unpack(f">{count}H", body[5:]))
            device.write_registers(address, values)
            return bytes([function]) + struct.pack(">HH", address, count)
        raise ModbusError(ExceptionCode.ILLEGAL_FUNCTION, f"function {function:#04x}")
    except ModbusError as error:
        return bytes([function | 0x80, int(error.code)])
