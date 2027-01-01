# rd5-probe

Read-only Modbus TCP probe for Atrea RD5 units. It checks the register map in
[docs/04-modbus-interface.md](../../docs/04-modbus-interface.md) against a real unit (milestone M1).

It only **reads** (FC02/03/04). It has no write code at all, and a test enforces that.

```bash
cd tools/rd5-probe
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python -m rd5_probe <unit-ip>          # decoded summary
.venv/bin/python -m rd5_probe <unit-ip> --json   # raw + decoded
```

Prerequisite: service parameter **3.15.1 Modbus TCP = YES** on the unit.
The unit accepts one Modbus client at a time, so stop any other client first.

Don't commit probe output containing IP addresses or serial numbers (public repository).
