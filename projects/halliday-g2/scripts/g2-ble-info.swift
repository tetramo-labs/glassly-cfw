#!/usr/bin/env swift
import CoreBluetooth
import Foundation

let serviceID = CBUUID(string: "04000400-0000-1000-8000-009078563412")
let responseID = CBUUID(string: "05000500-0000-1000-8000-009178563412")
let requestID = CBUUID(string: "06000600-0000-1000-8000-009278563412")

final class Probe: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    let name: String
    var central: CBCentralManager!
    var peer: CBPeripheral?
    var request: CBCharacteristic?
    var finished = false
    var result = [String: Any]()
    var stage = "bluetooth"

    init(_ name: String) { self.name = name }

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        if central.state == .poweredOn {
            stage = "discovery"
            let known = central.retrieveConnectedPeripherals(withServices: [serviceID])
            if let match = known.first(where: { $0.name == name || $0.name == name + "-LE" }) {
                connect(match)
            } else {
                central.scanForPeripherals(withServices: nil)
            }
        } else if [.unsupported, .unauthorized, .poweredOff].contains(central.state) {
            result["bluetooth_state"] = central.state.rawValue
            finished = true
        }
    }

    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
                        advertisementData: [String: Any], rssi RSSI: NSNumber) {
        let advertised = advertisementData[CBAdvertisementDataLocalNameKey] as? String
        let names = [advertised, peripheral.name]
        guard peer == nil, names.contains(name) || names.contains(name + "-LE") else { return }
        connect(peripheral)
    }

    func connect(_ peripheral: CBPeripheral) {
        if central.isScanning { central.stopScan() }
        peer = peripheral
        peripheral.delegate = self
        stage = "connection"
        central.connect(peripheral)
    }

    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        stage = "service_discovery"
        peripheral.discoverServices([serviceID])
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        finished = true
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
        finished = true
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard error == nil, let service = peripheral.services?.first(where: { $0.uuid == serviceID }) else {
            finished = true
            return
        }
        stage = "characteristic_discovery"
        peripheral.discoverCharacteristics([requestID, responseID], for: service)
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        request = service.characteristics?.first { $0.uuid == requestID }
        guard error == nil, request != nil, let response = service.characteristics?.first(where: { $0.uuid == responseID })
        else { finished = true; return }
        stage = "subscribe"
        peripheral.setNotifyValue(true, for: response)
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic,
                    error: Error?) {
        guard error == nil, characteristic.isNotifying, let request = request else { finished = true; return }
        let type: CBCharacteristicWriteType
        if request.properties.contains(.writeWithoutResponse) { type = .withoutResponse }
        else if request.properties.contains(.write) { type = .withResponse }
        else { finished = true; return }
        stage = "protocol_hello"
        peripheral.writeValue(Data([0x42, 0x46, 0x29, 0x14, 1, 0x14, 0, 0]), for: request, type: type)
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard characteristic.uuid == responseID, error == nil, let frame = characteristic.value,
              frame.count >= 8 else { return }
        if stage == "protocol_hello" && frame == Data([0x42, 0x46, 0x39, 0x14, 1, 0x14, 0, 0x10]),
           let request = request {
            let type: CBCharacteristicWriteType = request.properties.contains(.writeWithoutResponse) ? .withoutResponse : .withResponse
            stage = "device_info"
            peripheral.writeValue(Data([0x42, 0x46, 0x4d, 0x14, 5, 0x14, 0x20, 0]), for: request, type: type)
            return
        }
        if frame.count == 9, frame.prefix(2) == Data([0x42, 0x46]),
           frame[2] == frame.dropFirst(3).reduce(0, &+), frame[3..<8] == Data([0x14, 5, 0x14, 0x20, 0x21]) {
            result["reply_type"] = "0x21"
            result["device_status"] = Int(frame[8])
            stage = "device_info_status"
            finished = true
            return
        }
        guard frame.count >= 10,
              frame.prefix(2) == Data([0x42, 0x46]), frame[2] == frame.dropFirst(3).reduce(0, &+),
              frame[3..<8] == Data([0x14, 5, 0x14, 0x20, 0x17]),
              Int(frame[8]) * 256 + Int(frame[9]) == frame.count - 10,
              let info = try? JSONSerialization.jsonObject(with: frame.dropFirst(10)) as? [String: Any],
              info["model"] as? String == "Oasis", info["bt_name"] as? String == name,
              let firmware = info["firmware"] as? String, let build = info["build_no"] as? Int else { return }
        result = ["firmware": firmware, "build": build, "model": "Oasis"]
        stage = "device_info_received"
        finished = true
    }
}

guard CommandLine.arguments.count == 2,
      CommandLine.arguments[1].range(of: "^Halliday-G2-[a-fA-F0-9]{4}$", options: .regularExpression) != nil else {
    FileHandle.standardError.write(Data("Usage: swift g2-ble-info.swift Halliday-G2-XXXX\n".utf8))
    exit(1)
}
let probe = Probe(CommandLine.arguments[1])
probe.central = CBCentralManager(delegate: probe, queue: nil)
let deadline = Date().addingTimeInterval(25)
while !probe.finished && Date() < deadline {
    RunLoop.main.run(until: Date().addingTimeInterval(0.1))
}
if probe.central.state == .poweredOn { probe.central.stopScan() }
if let peer = probe.peer { probe.central.cancelPeripheralConnection(peer) }
probe.result["stage"] = probe.stage
print(String(decoding: try JSONSerialization.data(withJSONObject: probe.result, options: [.sortedKeys]), as: UTF8.self))
exit(probe.stage == "device_info_received" ? 0 : 2)
