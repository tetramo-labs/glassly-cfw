// SPDX-License-Identifier: MIT
import Foundation

public enum TextCommandError: Error, Equatable, LocalizedError {
    case coordinateOutOfRange
    case textTooLong(byteCount: Int)
    case nulNotSupported
    case invalidUTF8

    public var errorDescription: String? {
        switch self {
        case .coordinateOutOfRange: "Text coordinates must fit signed16-bit integers"
        case let .textTooLong(count): "Text contains \(count) bytes; mode15 permits at most255"
        case .nulNotSupported: "Mode15 does not accept NUL"
        case .invalidUTF8: "Mode15 requires strict UTF-8 with optional control bytes1..31"
        }
    }
}

public extension RasterCommands {
    static func builtinText(bytes: Data, x: Int, y: Int, options: UInt8 = 0x0F) throws -> Data {
        guard let sx = Int16(exactly: x), let sy = Int16(exactly: y) else {
            throw TextCommandError.coordinateOutOfRange
        }
        guard bytes.count <= 255 else { throw TextCommandError.textTooLong(byteCount: bytes.count) }
        guard !bytes.contains(0) else { throw TextCommandError.nulNotSupported }
        guard String(data: bytes, encoding: .utf8) != nil else { throw TextCommandError.invalidUTF8 }
        let ux = UInt16(bitPattern: sx), uy = UInt16(bitPattern: sy)
        var result = Data([15, UInt8(truncatingIfNeeded: ux), UInt8(ux >> 8),
                           UInt8(truncatingIfNeeded: uy), UInt8(uy >> 8), options, UInt8(bytes.count)])
        result += bytes
        return result
    }

    static func builtinText(_ text: String, x: Int, y: Int, options: UInt8 = 0x0F) throws -> Data {
        try builtinText(bytes: Data(text.utf8), x: x, y: y, options: options)
    }
}
