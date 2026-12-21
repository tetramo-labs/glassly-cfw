import Foundation

// Compile this with Glassly's own AizoSession and BinaryCodec.
let live = CommandLine.arguments.contains("--live")
var app = AizoSession()
app.start(pairing: true, now: live ? ProcessInfo.processInfo.systemUptime : 0)
func write(_ data: Data) {
    print(data.map { String(format: "%02x", $0) }.joined())
    fflush(stdout)
}
write(AizoSession.authorization())
var gestures = [String]()
var battery = [Bool]()
while let line = readLine() {
    if line == "end" { break }
    let chars = Array(line)
    let bytes = Data(stride(from: 0, to: chars.count, by: 2).map { UInt8(String(chars[$0...($0+1)]), radix: 16)! })
    for action in app.receive(bytes, now: live ? ProcessInfo.processInfo.systemUptime : 1) {
        switch action {
        case .write(let data): write(data)
        case .battery(let level, let charging) where live: print("battery \(level)% charging=\(charging)")
        case .battery(63, let charging): battery.append(charging)
        case .gesture(let name) where live: print("gesture \(name)")
        case .gesture(let name): gestures.append(name)
        case .ready where live: print("ready")
        case .verifyTouch where live: print("verify " + AizoSession.touch.map { String(format: "%02x", $0) }.joined())
        case .retryCharging where live: print("rejected retry on charger")
        case .rejected(let bound) where live: print("rejected bound=\(bound)")
        case .ready, .verifyTouch: break
        default: fatalError("unexpected action \(action)")
        }
    }
    if live {
        print(".")
        fflush(stdout)
    }
}
if live { exit(0) }
precondition(app.ready && battery == [false, true, false])
precondition(gestures == ["single_tap", "double_tap", "long_press", "tap_end", "swipe_up", "swipe_down"])
