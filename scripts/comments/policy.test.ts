import {expect, test} from "bun:test"

import {groupComments, judge} from "./policy"
import {scanComments} from "./scan"

const kept = (path: string, ...lines: string[]) => {
  const text = lines.join("\n")
  const comments = scanComments(path, text)!
  const removed = new Set(
    groupComments(text, comments).flatMap((group) => judge(text, group)?.remove ?? []),
  )
  return comments.filter((comment) => !removed.has(comment)).map(({start, end}) => text.slice(start, end))
}

const messages = (path: string, text: string) =>
  groupComments(text, scanComments(path, text)!).flatMap((group) => judge(text, group)?.message ?? [])

test("prose, banners, TODOs and commented-out code are banned", () => {
  expect(kept("a.ts", "// MARK: - Setup", "// TODO: later", "// run()", "/** Doubles n. */", "const f = 1 // why")).toEqual([])
})

test("directives a tool reads are kept, prose beside them is not", () => {
  expect(
    kept("a.ts", "// @ts-expect-error no types", "a()", "// the reason", "// eslint-disable-next-line no-var", "var b"),
  ).toEqual(["// @ts-expect-error no types", "// eslint-disable-next-line no-var"])
  expect(kept("a.swift", "// swift-tools-version: 5.9", "// About this package")).toEqual(["// swift-tools-version: 5.9"])
  expect(kept("a.yml", "- uses: a/b@0a1b # v4.2.1", "- uses: c/d@v1 # checks out")).toEqual(["# v4.2.1"])
})

test("a license is kept at the top of a file only", () => {
  expect(kept("a.swift", "// SPDX-License-Identifier: MIT", "// Wire format notes", "let a = 1")).toEqual([
    "// SPDX-License-Identifier: MIT",
  ])
  expect(kept("a.c", "/* Copyright (c) 2020 A", "   Permission is hereby granted, free of charge */", "int a;")).toHaveLength(1)
  expect(kept("a.ts", "const a = 1", "// Copyright notices are shown here")).toEqual([])
})

test("an external constraint names a listed vendor and stays short", () => {
  const constraint = "// external(macOS): it drops writes longer than the MTU."
  expect(kept("a.ts", constraint, "f()")).toEqual([constraint])
  expect(kept("a.ts", "// external(macOS): first line", "// second line", "f()")).toHaveLength(2)
  expect(messages("a.ts", constraint)).toEqual([])
  expect(messages("a.ts", "// external(our cache): order matters")[0]).toContain("names nothing in")
  expect(messages("a.ts", `// external(macOS): ${"long ".repeat(70)}`)[0]).toContain("at most 320 characters")
  expect(kept("a.ts", "// external iOS drops it")).toEqual([])
})
