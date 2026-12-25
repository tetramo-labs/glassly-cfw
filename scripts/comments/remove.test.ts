import {expect, test} from "bun:test"

import {removeComments} from "./remove"
import {scanComments} from "./scan"

const strip = (path: string, ...lines: string[]) => {
  const text = lines.join("\n")
  return removeComments(text, scanComments(path, text)!).split("\n")
}

test("a comment on its own lines goes with its lines and keeps one paragraph break", () => {
  expect(strip("a.ts", "const a = 1", "", "// about b", "// more", "const b = 2", "")).toEqual([
    "const a = 1",
    "",
    "const b = 2",
    "",
  ])
  expect(strip("a.ts", "const a = 1", "// about a", "", "// about b", "const b = 2", "")).toEqual([
    "const a = 1",
    "",
    "const b = 2",
    "",
  ])
  expect(strip("a.py", "a = 1", "", "", "# about f", "def f():", "    # body", "    return 1", "")).toEqual([
    "a = 1",
    "",
    "",
    "def f():",
    "    return 1",
    "",
  ])
})

test("no blank line is left at the edges of a file or a block", () => {
  expect(strip("a.ts", "// header", "", "f(() => {", "  // first", "", "  g()", "  // last", "})", "// end", "")).toEqual([
    "f(() => {",
    "  g()",
    "})",
    "",
  ])
})

test("trailing and inline comments leave the code around them valid", () => {
  expect(strip("a.ts", "f(/* first */ 1, 2) // why", "")).toEqual(["f(1, 2)", ""])
  expect(strip("a.c", "int/**/x;", "#define A 1 /* a */ \\", "  + 2", "")).toEqual(["int x;", "#define A 1 \\", "  + 2", ""])
  expect(strip("a.ts", "return /*", "*/ 1", "")).toEqual(["return", " 1", ""])
})

test("a comment-only JSX container goes, an empty function body stays", () => {
  expect(strip("a.tsx", "const a = () => {/* nothing */}", "const b = (", "  <A>", "    {/* row */}", "    <B />", "  </A>", ")", "")).toEqual([
    "const a = () => {}",
    "const b = (",
    "  <A>",
    "    <B />",
    "  </A>",
    ")",
    "",
  ])
})

test("text without comments is returned unchanged", () => {
  expect(strip("a.ts", "", "", "const a = 1", "", "")).toEqual(["", "", "const a = 1", "", ""])
})
