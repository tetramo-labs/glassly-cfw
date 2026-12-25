#if os(macOS)
    import Foundation
    import IOBluetooth
    import MemoMindCore

    public enum MemoMindBluetoothService: String, Sendable {
        case normal = "00007033-0000-1000-8000-00805f9b34fb"
        case ota = "00007034-0000-1000-8000-00805f9b34fb"
        case recording = "00002024-0000-1000-8000-00805f9b34fb"

        fileprivate var shortUUID: BluetoothSDPUUID16 {
            switch self {
            case .normal: 0x7033
            case .ota: 0x7034
            case .recording: 0x2024
            }
        }
    }

    public enum RFCOMMError: Error, CustomStringConvertible {
        case mainThreadRequired, reentrantOperation, connectionAlreadyAttempted, invalidAddress
        case invalidTimeout, notConnected, closed, receiveOverflow, invalidMTU, invalidCallback
        case timeout(String), io(String, IOReturn), serviceNotFound(String)

        public var description: String {
            switch self {
            case .mainThreadRequired: "IOBluetooth transport requires the main thread"
            case .reentrantOperation: "A transport operation is already running"
            case .connectionAlreadyAttempted: "Create a new transport for each connection attempt"
            case .invalidAddress: "Expected a six-byte Bluetooth address"
            case .invalidTimeout: "Timeout must be finite, positive, and at most 300 seconds"
            case .notConnected: "RFCOMM channel is not connected"
            case .closed: "RFCOMM channel closed"
            case .receiveOverflow: "RFCOMM receive queue exceeded its byte limit"
            case .invalidMTU: "RFCOMM channel reported a zero MTU"
            case .invalidCallback: "IOBluetooth delivered an invalid data callback"
            case let .timeout(operation): "RFCOMM \(operation) timed out"
            case let .io(operation, status): "RFCOMM \(operation) failed: \(String(format: "0x%08x", status))"
            case let .serviceNotFound(uuid): "SDP did not advertise RFCOMM service \(uuid)"
            }
        }
    }

    public struct RFCOMMTraffic {
        public enum Kind: String, Sendable { case receive, transmitSubmission, transmitCompletion }
        public let kind: Kind
        public let data: Data
        public let status: IOReturn?
        public let timestamp: Date
        public let uptime: TimeInterval
    }

    public struct PairedBluetoothDevice: Sendable {
        public let address: String
        public let name: String?
        public let connected: Bool
    }

    public struct BluetoothHostStatus: Sendable {
        public let available: Bool
        public let powerState: Int?
        public let address: String?
        public let name: String?
    }

    public final class MacRFCOMMTransport: MemoMindTransport {
        public private(set) var serviceDiscoverySource: String?
        public private(set) var resolvedChannelID: UInt8?
        private let session: RFCOMMSession
        private let connectTimeout: TimeInterval
        private let writeTimeout: TimeInterval
        private var busy = false
        private var attempted = false

        public static func pairedDevices() throws -> [PairedBluetoothDevice] {
            guard Thread.isMainThread else { throw RFCOMMError.mainThreadRequired }
            return (IOBluetoothDevice.pairedDevices() as? [IOBluetoothDevice] ?? []).compactMap {
                guard let address = $0.addressString else { return nil }
                return PairedBluetoothDevice(address: address, name: $0.name, connected: $0.isConnected())
            }
        }

        public static func hostStatus() throws -> BluetoothHostStatus {
            guard Thread.isMainThread else { throw RFCOMMError.mainThreadRequired }
            guard let host = IOBluetoothHostController.default() else {
                return BluetoothHostStatus(available: false, powerState: nil, address: nil, name: nil)
            }
            return BluetoothHostStatus(available: true, powerState: Int(host.powerState.rawValue),
                                       address: host.addressAsString(), name: host.nameAsString())
        }

        public init(connectTimeout: TimeInterval = 20, writeTimeout: TimeInterval = 10,
                    receiveLimit: Int = 1_048_576,
                    traffic: ((RFCOMMTraffic) throws -> Void)? = nil)
        {
            self.connectTimeout = connectTimeout
            self.writeTimeout = writeTimeout
            session = RFCOMMSession(receiveLimit: receiveLimit, traffic: traffic)
        }

        deinit {
            let retiring = session
            if Thread.isMainThread {
                retiring.fail(RFCOMMError.closed)
            } else {
                DispatchQueue.main.async { retiring.fail(RFCOMMError.closed) }
            }
        }

        public func connect(address: String, service: MemoMindBluetoothService) throws {
            try begin()
            defer { busy = false }
            try validateTimeout(connectTimeout)
            try checkHealth()
            guard !attempted else { throw RFCOMMError.connectionAlreadyAttempted }
            let parts = address.replacingOccurrences(of: "-", with: ":").split(separator: ":", omittingEmptySubsequences: false)
            guard parts.count == 6, parts.allSatisfy({ part in
                part.utf8.count == 2 && part.utf8.allSatisfy {
                    (48 ... 57).contains($0) || (65 ... 70).contains($0) || (97 ... 102).contains($0)
                }
            }),
                let device = IOBluetoothDevice(addressString: parts.joined(separator: ":")),
                let uuid = IOBluetoothSDPUUID(uuid16: service.shortUUID)
            else {
                throw RFCOMMError.invalidAddress
            }
            attempted = true
            session.device = device
            let deadline = ProcessInfo.processInfo.systemUptime + connectTimeout
            do {
                // external(macOS): a repeated SDP query can update the cache without ever calling its completion delegate.
                var serviceRecord = device.getServiceRecord(for: uuid)
                if serviceRecord != nil {
                    serviceDiscoverySource = "cached-sdp"
                } else {
                    session.sdpPending = true
                    session.keepAlive = session
                    let queryStatus = device.performSDPQuery(session, uuids: [uuid])
                    if queryStatus != kIOReturnSuccess {
                        session.sdpPending = false
                        session.releaseIfQuiescent()
                        throw RFCOMMError.io("SDP submission", queryStatus)
                    }
                    try wait(until: deadline, operation: "SDP") { !self.session.sdpPending }
                    serviceRecord = device.getServiceRecord(for: uuid)
                    serviceDiscoverySource = "fresh-sdp"
                }
                guard let record = serviceRecord else {
                    throw RFCOMMError.serviceNotFound(service.rawValue)
                }
                var channelID: BluetoothRFCOMMChannelID = 0
                let status = record.getRFCOMMChannelID(&channelID)
                guard status == kIOReturnSuccess, (1 ... 30).contains(channelID) else {
                    throw RFCOMMError.serviceNotFound(service.rawValue)
                }
                resolvedChannelID = channelID
                session.openPending = true
                session.channelActive = true
                session.keepAlive = session
                let openStatus = device.openRFCOMMChannelAsync(&session.channel, withChannelID: channelID, delegate: session)
                if openStatus != kIOReturnSuccess {
                    session.openPending = false
                    session.channelActive = false
                    session.releaseIfQuiescent()
                    throw RFCOMMError.io("open submission", openStatus)
                }
                try wait(until: deadline, operation: "open") { !self.session.openPending }
                guard session.channel != nil, session.connected else { throw RFCOMMError.notConnected }
            } catch {
                session.fail(error)
                throw error
            }
        }

        public func read(timeout: TimeInterval) throws -> Data {
            try begin()
            defer { busy = false }
            try validateTimeout(timeout)
            try requireConnected()
            try wait(until: ProcessInfo.processInfo.systemUptime + timeout, operation: "read") {
                !self.session.received.isEmpty
            }
            let result = session.received.removeFirst()
            session.receivedBytes -= result.count
            return result
        }

        public func write(_ data: Data) throws {
            try begin()
            defer { busy = false }
            try validateTimeout(writeTimeout)
            try requireConnected()
            guard let channel = session.channel else { throw RFCOMMError.notConnected }
            let mtu = Int(channel.getMTU())
            guard mtu > 0 else { throw RFCOMMError.invalidMTU }
            let deadline = ProcessInfo.processInfo.systemUptime + writeTimeout
            do {
                var offset = 0
                while offset < data.count {
                    try checkHealth()
                    guard ProcessInfo.processInfo.systemUptime < deadline else { throw RFCOMMError.timeout("write") }
                    let length = min(mtu, Int(UInt16.max), data.count - offset)
                    let start = data.startIndex + offset
                    let chunk = Data(data[start ..< (start + length)])
                    try session.record(.transmitSubmission, data: chunk)
                    try requireConnected()
                    let buffer = NSMutableData(data: chunk)
                    session.writeBuffer = buffer
                    session.keepAlive = session
                    let status = channel.writeAsync(buffer.mutableBytes, length: UInt16(length), refcon: buffer.mutableBytes)
                    if status != kIOReturnSuccess {
                        session.writeBuffer = nil
                        session.releaseIfQuiescent()
                        throw RFCOMMError.io("write submission", status)
                    }
                    try wait(until: deadline, operation: "write") { self.session.writeBuffer == nil }
                    offset += length
                }
            } catch {
                session.fail(error)
                throw error
            }
        }

        public func checkHealth() throws {
            guard Thread.isMainThread else { throw RFCOMMError.mainThreadRequired }
            if let error = session.failure {
                throw error
            }
        }

        public func drainReceived() throws -> [Data] {
            try begin()
            defer { busy = false }
            try checkHealth()
            let result = session.received
            session.received.removeAll(keepingCapacity: true)
            session.receivedBytes = 0
            return result
        }

        public var lastFailure: Error? {
            session.failure
        }

        public var lastCloseStatus: IOReturn? {
            session.lastCloseStatus
        }

        public func close() {
            precondition(Thread.isMainThread, "IOBluetooth close requires the main thread")
            session.fail(RFCOMMError.closed)
        }

        private func begin() throws {
            guard Thread.isMainThread else { throw RFCOMMError.mainThreadRequired }
            guard !busy else { throw RFCOMMError.reentrantOperation }
            busy = true
            _ = RunLoop.main.run(mode: .default, before: Date(timeIntervalSinceNow: 0.001))
        }

        private func validateTimeout(_ value: TimeInterval) throws {
            guard value.isFinite, value > 0, value <= 300 else { throw RFCOMMError.invalidTimeout }
        }

        private func requireConnected() throws {
            try checkHealth()
            guard session.connected else { throw RFCOMMError.notConnected }
        }

        private func wait(until deadline: TimeInterval, operation: String, done: () -> Bool) throws {
            while true {
                try checkHealth()
                if done() {
                    return
                }
                let remaining = deadline - ProcessInfo.processInfo.systemUptime
                guard remaining > 0 else { throw RFCOMMError.timeout(operation) }
                _ = RunLoop.main.run(mode: .default, before: Date(timeIntervalSinceNow: min(remaining, 0.01)))
            }
        }
    }

    private final class RFCOMMSession: NSObject, IOBluetoothRFCOMMChannelDelegate {
        var device: IOBluetoothDevice?
        var channel: IOBluetoothRFCOMMChannel?
        var sdpPending = false
        var openPending = false
        var connected = false
        var channelActive = false
        var failure: Error?
        var lastCloseStatus: IOReturn?
        var received: [Data] = []
        var receivedBytes = 0
        var writeBuffer: NSMutableData?
        // external(macOS): IOBluetooth may never deliver a completion after a timeout, so the session stays pinned.
        var keepAlive: RFCOMMSession?
        let receiveLimit: Int
        let traffic: ((RFCOMMTraffic) throws -> Void)?

        init(receiveLimit: Int, traffic: ((RFCOMMTraffic) throws -> Void)?) {
            self.receiveLimit = max(0, min(receiveLimit, 16 * 1_048_576))
            self.traffic = traffic
        }

        func record(_ kind: RFCOMMTraffic.Kind, data: Data, status: IOReturn? = nil) throws {
            try traffic?(RFCOMMTraffic(kind: kind, data: data, status: status,
                                       timestamp: Date(), uptime: ProcessInfo.processInfo.systemUptime))
        }

        func releaseIfQuiescent() {
            if !sdpPending, !openPending, !channelActive, writeBuffer == nil {
                keepAlive = nil
            }
        }

        func fail(_ error: Error) {
            if failure == nil {
                failure = error
            }
            connected = false
            if let channel {
                lastCloseStatus = channel.close()
            }
            releaseIfQuiescent()
        }

        @objc func sdpQueryComplete(_ device: IOBluetoothDevice!, status: IOReturn) {
            precondition(Thread.isMainThread)
            guard device === self.device, sdpPending else { return }
            sdpPending = false
            if status != kIOReturnSuccess {
                fail(RFCOMMError.io("SDP completion", status))
            }
            releaseIfQuiescent()
        }

        func rfcommChannelOpenComplete(_ channel: IOBluetoothRFCOMMChannel!, status: IOReturn) {
            precondition(Thread.isMainThread)
            guard openPending else { return }
            openPending = false
            if self.channel == nil {
                self.channel = channel
            }
            if status != kIOReturnSuccess {
                channelActive = false
                _ = channel?.setDelegate(nil)
                fail(RFCOMMError.io("open completion", status))
            } else if failure != nil {
                lastCloseStatus = channel?.close()
            } else {
                connected = true
            }
            releaseIfQuiescent()
        }

        func rfcommChannelClosed(_ channel: IOBluetoothRFCOMMChannel!) {
            precondition(Thread.isMainThread)
            guard channel === self.channel else { return }
            connected = false
            channelActive = false
            _ = channel?.setDelegate(nil)
            writeBuffer = nil
            if failure == nil {
                failure = RFCOMMError.closed
            }
            releaseIfQuiescent()
        }

        func rfcommChannelData(_ channel: IOBluetoothRFCOMMChannel!, data pointer: UnsafeMutableRawPointer!, length: Int) {
            precondition(Thread.isMainThread)
            guard channel === self.channel, failure == nil else { return }
            guard length >= 0, length == 0 || pointer != nil else { fail(RFCOMMError.invalidCallback); return }
            guard length > 0 else { return }
            guard received.count < 4096, length <= receiveLimit - receivedBytes else {
                fail(RFCOMMError.receiveOverflow); return
            }
            let data = Data(bytes: pointer, count: length)
            do { try record(.receive, data: data) }
            catch { fail(error); return }
            guard failure == nil else { return }
            received.append(data)
            receivedBytes += length
        }

        func rfcommChannelWriteComplete(_ channel: IOBluetoothRFCOMMChannel!, refcon: UnsafeMutableRawPointer!, status: IOReturn) {
            precondition(Thread.isMainThread)
            guard channel === self.channel, let buffer = writeBuffer, buffer.mutableBytes == refcon else { return }
            writeBuffer = nil
            do { try record(.transmitCompletion, data: buffer as Data, status: status) }
            catch { fail(error) }
            if status != kIOReturnSuccess {
                fail(RFCOMMError.io("write completion", status))
            }
            releaseIfQuiescent()
        }
    }
#endif
