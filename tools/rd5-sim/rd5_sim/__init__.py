# SPDX-License-Identifier: Apache-2.0
"""Simulator of an Atrea DUPLEX unit with RD5 control, speaking Modbus TCP.

Used for firmware development and CI until (and alongside) the real units.
Behaviour follows docs/04-modbus-interface.md; where the real units' behaviour is
unknown, the simulator's choice is listed in tools/rd5-sim/README.md.
"""
