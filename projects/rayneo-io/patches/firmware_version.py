STOCK_OS = b"Strix OS 1.0.8"
STOCK_BUILD = b'BUILD_VER="13"\n'


def has_stock_version(image):
    return (image.count(STOCK_OS) == 3
            and image.count(STOCK_OS + b"\0") == 1
            and image.count(b"NuttX-" + STOCK_OS + b"\n") == 1
            and image.count(STOCK_BUILD) == 1
            and b'SW_VER="' + STOCK_OS + b'"\n' + STOCK_BUILD in image)
