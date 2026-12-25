// SPDX-License-Identifier: MIT
enum BundleReferenceVectors {
    static let cases: [(name: String, children: [String], wire: String)] = [
        ("empty", [], "0800"),
        ("geometry", ["2400"], "080102002400"),
        ("copy-then-delta", ["096400b4003f001f006500b5003f001f00", "0300000101010080"], "08021100096400b4003f001f006500b5003f001f0008000300000101010080"),
        ("reset-geometry", ["290000010000", "2400"], "0802060029000001000002002400"),
        ("highbit-image", ["93010000000000000000"], "08010a0093010000000000000000"),
    ]
}
