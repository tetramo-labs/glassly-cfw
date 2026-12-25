// SPDX-License-Identifier: MIT
import Foundation

public enum BundleCommandError: Error, Equatable, LocalizedError {
    case tooManyCommands(Int)
    case emptyCommand(index: Int)
    case commandTooLarge(index: Int, length: Int)
    case unsupportedMode(index: Int, mode: UInt8)
    case invalidEnvelope(index: Int, mode: UInt8)
    case capacityExceeded(maximumCommandBytes: Int)
    public var errorDescription: String? {
        switch self {
        case let .tooManyCommands(count): "Bundle count \(count) exceeds255"
        case let .emptyCommand(index): "Bundle command \(index) is empty"
        case let .commandTooLarge(index, length): "Bundle command \(index) length \(length) exceedsLE16"
        case let .unsupportedMode(index, mode): "Bundle command \(index) has unsupported mode \(mode)"
        case let .invalidEnvelope(index, mode): "Bundle command \(index) has an invalid mode \(mode) envelope"
        case let .capacityExceeded(maximum): "Bundle exceeds current MemoMind \(maximum)-byte admission limit"
        }
    }
}

public extension RasterCommands {
    static func bundle(_ commands: [Data], maximumCommandBytes: Int = Self.maximumCommandBytes) throws -> Data {
        guard (2...65535).contains(maximumCommandBytes) else { throw BundleCommandError.capacityExceeded(maximumCommandBytes: maximumCommandBytes) }
        guard commands.count <= 255 else { throw BundleCommandError.tooManyCommands(commands.count) }
        var total = 2
        for (index, command) in commands.enumerated() {
            guard !command.isEmpty else { throw BundleCommandError.emptyCommand(index: index) }
            guard command.count <= 65535 else { throw BundleCommandError.commandTooLarge(index: index, length: command.count) }
            let rawMode = command[command.startIndex], mode = rawMode & 0x7F
            let minimum: Int
            switch mode {
            case 3: minimum = rawMode & 0x80 == 0 ? 8 : 12
            case 6: minimum = 3
            case 9: minimum = rawMode & 0x80 == 0 ? 17 : 33
            case 15: minimum = 7
            case 19: minimum = 10
            case 20: minimum = 11
            case 36: minimum = 2
            case 37: minimum = 5
            case 38: minimum = 10
            case 39: minimum = 7
            case 40: minimum = 9
            case 41: minimum = 6
            default: throw BundleCommandError.unsupportedMode(index: index, mode: rawMode)
            }
            guard command.count >= minimum,
                  mode != 15 || command.count == 7 + Int(command[command.startIndex + 6]),
                  mode != 19 || command.count == 10,
                  mode != 20 || command.count == 11 + Int(command[command.startIndex + 10])
            else {
                throw BundleCommandError.invalidEnvelope(index: index, mode: rawMode)
            }
            let remaining = maximumCommandBytes - total
            guard remaining >= 2, command.count <= remaining - 2 else {
                throw BundleCommandError.capacityExceeded(maximumCommandBytes: maximumCommandBytes)
            }
            total += 2 + command.count
        }
        var result = Data([8, UInt8(commands.count)])
        result.reserveCapacity(total)
        for command in commands {
            result += [UInt8(truncatingIfNeeded: command.count), UInt8(command.count >> 8)]
            result += command
        }
        return result
    }
}
