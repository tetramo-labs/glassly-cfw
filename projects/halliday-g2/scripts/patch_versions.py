"""Fixed-width version experiment for the pinned Halliday G2 build 2279 images."""

OLD_VERSION = b"1.2.0.202610232100"
NEW_VERSION = b"1.2.1.202611240200"
OLD_BUILD = b"2279"
NEW_BUILD = b"2280"
VERSION_OFFSETS = {
    "nuttx_ap.bin": (0x1377D8, 0x21F878),
    "nuttx_bth.bin": (0x14F528, 0x18AEDB),
    "nuttx_apc1.bin": (0xA3A67, 0xCF482),
}
BUILD_OFFSETS = {
    "nuttx_ap.bin": 0x111FC4,
    "nuttx_bth.bin": 0x18D7A4,
    "nuttx_apc1.bin": 0xD8620,
}
AP_INSTRUCTIONS = (
    (0x4F3EF2, bytes.fromhex("40f6e700"), bytes.fromhex("40f6e800")),
    (0x4F411E, bytes.fromhex("40f6e701"), bytes.fromhex("40f6e801")),
)


def bump_versions(payloads):
    result = dict(payloads)
    for name, offsets in VERSION_OFFSETS.items():
        original = payloads[name]
        if original.count(OLD_VERSION) != len(offsets) or original.count(OLD_BUILD) != 1:
            raise ValueError(f"Unexpected version inventory in {name}. Use the captured build 2279 images.")
        patches = [(offset, OLD_VERSION, NEW_VERSION) for offset in offsets]
        patches.append((BUILD_OFFSETS[name], OLD_BUILD, NEW_BUILD))
        if name == "nuttx_ap.bin":
            patches.extend(AP_INSTRUCTIONS)
        data = bytearray(original)
        for offset, old, new in patches:
            if len(old) != len(new) or original[offset:offset + len(old)] != old:
                raise ValueError(f"Version patch mismatch in {name} at {offset:#x}. Use the captured build 2279 images.")
            data[offset:offset + len(old)] = new
        result[name] = bytes(data)
    return result
