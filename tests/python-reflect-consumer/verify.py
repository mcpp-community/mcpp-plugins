#!/usr/bin/env python3
"""Import the reflected extension and assert the automatically bound surface."""
import pathlib
import sys

stage = pathlib.Path(sys.argv[1])
sys.path.insert(0, str(stage))

import fast_ops

assert fast_ops.add(17, 25) == 42
assert fast_ops.mul(2.5, 4.0) == 10.0
assert fast_ops.is_even(42) is True
assert fast_ops.is_even(41) is False
assert fast_ops.greet("mcpp") == "Hello, mcpp!"
assert fast_ops.doubled([1, 2, 3]) == [2, 4, 6]

try:
    fast_ops.raise_if_negative(-1)
except Exception as exc:
    assert isinstance(exc, (ValueError, RuntimeError)), type(exc)
else:
    raise AssertionError("a negative value did not raise")

print("python-reflect-consumer ok")
