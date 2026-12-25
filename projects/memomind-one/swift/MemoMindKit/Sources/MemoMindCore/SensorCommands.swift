// SPDX-License-Identifier: MIT
import Foundation

public enum SensorCommandError: Error, Equatable, LocalizedError {
    case unsigned16OutOfRange(field: String)
    public var errorDescription: String? {
        switch self {
        case let .unsigned16OutOfRange(field): "\(field) must be an integer from0 through65535"
        }
    }
}

public enum SensorCommands {
    private static func u16(_ value: Int, _ field: String) throws -> [UInt8] {
        guard let word = UInt16(exactly: value) else { throw SensorCommandError.unsigned16OutOfRange(field: field) }
        return [UInt8(truncatingIfNeeded: word), UInt8(word >> 8)]
    }

    public static func compassStop() -> Data {
        Data([10, 0])
    }

    public static func compassStart() -> Data {
        Data([10, 1])
    }

    public static func compassStart(intervalMilliseconds: Int, minimumChange: Int) throws -> Data {
        try Data([10, 2] + u16(intervalMilliseconds, "intervalMilliseconds") + u16(minimumChange, "minimumChange"))
    }

    public static func alsQuery() -> Data {
        Data([16, 0])
    }

    public static func alsStop() -> Data {
        Data([16, 2])
    }

    public static func alsStart(intervalMilliseconds: Int = 500, minimumDelta: Int = 1,
                                heartbeatMilliseconds: Int = 5000, bindToFramebufferLease: Bool = false) throws -> Data
    {
        try Data([16, 1, bindToFramebufferLease ? 1 : 0] + u16(intervalMilliseconds, "intervalMilliseconds") +
            u16(minimumDelta, "minimumDelta") + u16(heartbeatMilliseconds, "heartbeatMilliseconds"))
    }
}
