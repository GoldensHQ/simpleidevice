// swift-tools-version: 5.9
import PackageDescription
import Foundation

let packageDirectory = URL(fileURLWithPath: #filePath).deletingLastPathComponent()
let repositoryRoot = packageDirectory.deletingLastPathComponent()
let includeDirectory = repositoryRoot.appendingPathComponent("include").path
let libplistIncludeDirectory = repositoryRoot.deletingLastPathComponent()
    .appendingPathComponent("libplist/include").path
let glueIncludeDirectory = repositoryRoot.deletingLastPathComponent()
    .appendingPathComponent("libimobiledevice-glue/include").path
let defaultLibraryDirectory = repositoryRoot.appendingPathComponent("src/.libs").path
let libraryDirectory = ProcessInfo.processInfo.environment["SIMPLEIDEVICE_LIBRARY_DIR"]
    ?? defaultLibraryDirectory

let package = Package(
    name: "SimpleIDevice",
    products: [
        .library(name: "SimpleIDevice", targets: ["SimpleIDevice"]),
    ],
    targets: [
        .target(
            name: "CSimpleIDevice",
            path: "Sources/CSimpleIDevice",
            sources: ["shim.c"],
            publicHeadersPath: "include",
            cSettings: [
                .unsafeFlags(["-I\(includeDirectory)", "-I\(libplistIncludeDirectory)", "-I\(glueIncludeDirectory)"]),
            ]
        ),
        .target(
            name: "SimpleIDevice",
            dependencies: ["CSimpleIDevice"],
            path: "Sources/SimpleIDevice",
            exclude: ["Developer.swift", "ZSign.swift"],
            swiftSettings: [
                .unsafeFlags(["-Xcc", "-I\(includeDirectory)", "-I\(libplistIncludeDirectory)", "-I\(glueIncludeDirectory)"]),
            ],
            linkerSettings: [
                .linkedLibrary("imobiledevice-1.0"),
                .linkedLibrary("imobiledevice-glue-1.0"),
                .linkedLibrary("usbmuxd-2.0"),
                .linkedLibrary("plist-2.0"),
                .linkedLibrary("curl"),
                .linkedLibrary("ssl"),
                .linkedLibrary("crypto"),
                .linkedLibrary("z"),
                .unsafeFlags(["-L\(libraryDirectory)", "-Xlinker", "-rpath", "-Xlinker", libraryDirectory]),
            ]
        ),
    ]
)
