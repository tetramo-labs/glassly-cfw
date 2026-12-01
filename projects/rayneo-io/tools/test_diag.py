import struct
from probe import parse_diag


def test_diag_old_prefix_and_v11_metrics():
    prefix = bytes([0x15, 2]) + struct.pack("<IIBbbII", 1, 2, 5, 0, 0, 3, 4)
    assert len(prefix) == 21
    assert parse_diag(prefix)["tick"] == 4
    v10 = prefix + struct.pack("<IIIIH", 1000, 500, 400, 500, 256)
    assert parse_diag(v10)["heap_free"] == 500
    assert "scene_renders" not in parse_diag(v10)
    v11 = v10 + struct.pack("<IIHH", 12, 10, 5, 99)
    out = parse_diag(v11)
    assert out["scene_renders"] == 12
    assert out["scene_copies"] == 10
    assert out["scene_last_ms"] == 5
    assert out["scene_max_ms"] == 99


def test_diag_head_metrics_and_truncated_extension():
    prefix = bytes([0x15, 2]) + bytes(49)
    v13 = prefix + struct.pack("<IBBB", 300, 2, 45, 1)
    out = parse_diag(v13)
    assert out["head_events"] == 300
    assert out["head_direction"] == 2
    assert out["head_angle"] == 45
    assert out["head_config"] == 1
    for length in range(51, 58):
        assert "head_events" not in parse_diag(v13[:length])


def test_diag_imu_metrics_and_truncated_extension():
    prefix = bytes([0x15, 2]) + bytes(49) + struct.pack("<IBBB", 3, 1, 30, 1)
    v16 = prefix + struct.pack("<hHBb", -123, 7, 6, -5)
    out = parse_diag(v16)
    assert out["head_pitch"] == -12.3
    assert out["cfw_head_events"] == 7
    assert out["sensors"] == 6
    assert out["sensor_rc"] == -5
    assert out["head_config"] == 1
    for length in range(58, 64):
        assert "head_pitch" not in parse_diag(v16[:length])


def test_diag_neck_probe_and_truncated_extension():
    v16 = bytes([0x15, 2]) + bytes(49) + struct.pack("<IBBB", 0, 0, 18, 1) + struct.pack("<hHBb", -500, 4, 2, 0)
    v17 = v16 + struct.pack("<BBBBBBBBBf", 2, 0, 1, 1, 1, 3, 0, 1, 0, 18.0)
    out = parse_diag(v17)
    assert out["probe"] == 2
    assert (out["neck_started"], out["neck_resumed"], out["neck_initialized"]) == (1, 1, 1)
    assert out["neck_handlers"] == 3
    assert out["neck_bound"] == 1
    assert out["neck_threshold"] == 18.0
    for length in range(64, 77):
        assert "probe" not in parse_diag(v17[:length])
