// swift-tools-version: 5.9
import PackageDescription

let package = Package(
  name: "rayneo-io-suite",
  platforms: [
    .macOS(.v14)
  ],
  targets: [
    .executableTarget(
      name: "rayneo-io-suite",
      path: "Sources/rayneo-io-suite",
      linkerSettings: [
        .linkedFramework("CoreBluetooth")
      ]
    )
  ]
)
