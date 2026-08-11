// swift-tools-version: 6.0

import PackageDescription

let package = Package(
  name: "MacIMEKit",
  platforms: [
    // Swift's C++ interoperability runtime is available from macOS 13.3.
    .macOS("13.3")
  ],
  products: [
    .library(name: "MacIMEKitC", targets: ["MacIMEKitC"]),
    .library(name: "MacIMEKit", targets: ["MacIMEKit"]),
    .executable(name: "macime", targets: ["macime"]),
  ],
  dependencies: [
    .package(
      url: "https://github.com/apple/swift-argument-parser",
      from: "1.8.2"
    )
  ],
  targets: [
    .target(
      name: "MacIMEKitC",
      linkerSettings: [
        .linkedFramework("ApplicationServices"),
        .linkedFramework("Carbon"),
        .linkedFramework("CoreFoundation"),
        .linkedFramework("CoreGraphics"),
      ]
    ),
    .target(
      name: "MacIMEKit",
      dependencies: ["MacIMEKitC"]
    ),
    .executableTarget(
      name: "macime",
      dependencies: [
        "MacIMEKit",
        .product(
          name: "ArgumentParser",
          package: "swift-argument-parser"
        ),
      ],
      swiftSettings: [
        .interoperabilityMode(.Cxx)
      ]
    ),
    .executableTarget(
      name: "MacIMEKitCConsumerSmoke",
      dependencies: ["MacIMEKitC"],
      path: "Tests/ConsumerSmoke/C"
    ),
    .executableTarget(
      name: "MacIMEKitCxxConsumerSmoke",
      dependencies: ["MacIMEKit"],
      path: "Tests/ConsumerSmoke/Cxx"
    ),
    .executableTarget(
      name: "MacIMEKitSwiftConsumerSmoke",
      dependencies: ["MacIMEKit"],
      path: "Tests/ConsumerSmoke/Swift",
      swiftSettings: [
        .interoperabilityMode(.Cxx)
      ]
    ),
    .executableTarget(
      name: "MacIMEKitCDeterministicTests",
      dependencies: ["MacIMEKitC"],
      path: "Tests/DeterministicC"
    ),
    .testTarget(
      name: "MacIMEKitCTests",
      dependencies: ["MacIMEKitC"]
    ),
    .testTarget(
      name: "MacIMEKitTests",
      dependencies: ["MacIMEKit"],
      swiftSettings: [
        .interoperabilityMode(.Cxx)
      ]
    ),
    .testTarget(
      name: "macimeTests",
      dependencies: ["macime"],
      swiftSettings: [
        .interoperabilityMode(.Cxx)
      ]
    ),
  ],
  cLanguageStandard: .c17,
  cxxLanguageStandard: .cxx2b
)
