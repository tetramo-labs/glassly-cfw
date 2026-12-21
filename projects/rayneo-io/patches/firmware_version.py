def has_version(image, os_name, build):
    return (image.count(os_name) == 3
            and image.count(os_name + b"\0") == 1
            and image.count(b"NuttX-" + os_name + b"\n") == 1
            and image.count(build) == 1
            and b'SW_VER="' + os_name + b'"\n' + build in image)


def version_ops(image, base):
    if not has_version(image, base.stock_os, base.stock_build):
        raise ValueError("unexpected Strix OS version fields in stock image")
    if (base.cfw_os, base.cfw_build) == (base.stock_os, base.stock_build):
        return []
    ops = []
    start = 0
    for _ in range(3):
        offset = image.index(base.stock_os, start)
        ops.append({"offset": offset, "old": base.stock_os.hex(), "new": base.cfw_os.hex(),
                    "desc": "Strix OS version"})
        start = offset + len(base.stock_os)

    # Keep the build-info text contiguous and its footer at the original offset.
    offset = image.index(base.stock_build, start)
    old = image[offset:image.index(b"\0", offset)]
    new = (base.cfw_build + old[len(base.stock_build):]).ljust(len(old), b"\0")
    if len(new) != len(old) or len(base.cfw_os) != len(base.stock_os):
        raise ValueError("Strix version does not fit in the image")
    ops.append({"offset": offset, "old": old.hex(), "new": new.hex(), "desc": "Strix OS build number"})
    return ops
