"""In-place Strix version edits shared by the three RayNeo iO NuttX images."""

STOCK_OS = b"Strix OS 1.0.4"
CFW_OS = b"Strix OS 2.0.0"
STOCK_BUILD = b'BUILD_VER="12"\n'
CFW_BUILD = b'BUILD_VER="0"\n'


def has_version(image, os_name, build):
    return (image.count(os_name) == 3
            and image.count(os_name + b"\0") == 1
            and image.count(b"NuttX-" + os_name + b"\n") == 1
            and image.count(build) == 1
            and b'SW_VER="' + os_name + b'"\n' + build in image)


def version_ops(image):
    if not has_version(image, STOCK_OS, STOCK_BUILD):
        raise ValueError("unexpected Strix OS version fields in stock image")
    ops = []
    start = 0
    for _ in range(3):
        offset = image.index(STOCK_OS, start)
        ops.append({"offset": offset, "old": STOCK_OS.hex(), "new": CFW_OS.hex(),
                    "desc": "Strix OS version"})
        start = offset + len(STOCK_OS)

    # Keep the build-info text contiguous and its footer at the original offset.
    offset = image.index(STOCK_BUILD, start)
    old = image[offset:image.index(b"\0", offset)]
    new = (CFW_BUILD + old[len(STOCK_BUILD):]).ljust(len(old), b"\0")
    if len(new) != len(old) or len(CFW_OS) != len(STOCK_OS):
        raise ValueError("Strix version does not fit in the image")
    ops.append({"offset": offset, "old": old.hex(), "new": new.hex(),
                "desc": "Strix OS build number"})
    return ops
