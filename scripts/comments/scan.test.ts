import {expect, test} from "bun:test"

import {scanComments} from "./scan"

const found = (path: string, ...lines: string[]) => {
  const text = lines.join("\n")
  return scanComments(path, text)?.map(({start, end}) => text.slice(start, end))
}

test("TypeScript strings, templates, regexes and JSX text hold no comments", () => {
  expect(
    found(
      "a.tsx",
      'const url = "https://x" // one',
      "const t = `// ${a /* two */} //`",
      "const r = /\\/\\/ [/*]/",
      "const j = <A b={1 /* three */}>// text {/* four */}</A>",
      "f(/* five */)",
    ),
  ).toEqual(["// one", "/* two */", "/* three */", "/* four */", "/* five */"])
})

test("Swift raw strings, interpolation and nested comments", () => {
  expect(
    found(
      "a.swift",
      'let a = "// \\(f("//")) //" // one',
      'let b = #"\\" // "# // two',
      'let c = """',
      '  // "quoted" text',
      '  """ /* three /* nested */ still */',
      "let d = 4 / 2 // four",
    ),
  ).toEqual(["// one", "// two", "/* three /* nested */ still */", "// four"])
})

test("Kotlin templates, raw strings and chars", () => {
  expect(
    found("a.kt", `val a = "\${m["//"]} //" // one`, 'val b = """ // \\""" // two', "val c = '\"' // three", "val d = '\\'' // four"),
  ).toEqual(["// one", "// two", "// three", "// four"])
})

test("C, C#, Rust, Java and Gradle strings", () => {
  expect(found("a.c", "char c = '\"'; // one", 'char *s = "/*"; /* two */')).toEqual(["// one", "/* two */"])
  expect(found("a.cpp", "int n = 1'000'000; // one", 'auto s = R"x(// )" )x"; // two')).toEqual(["// one", "// two"])
  expect(found("a.cs", 'var a = @"c:\\"; // one', 'var b = $"{x["//"]} //"; // two')).toEqual(["// one", "// two"])
  expect(found("a.rs", "fn f<'a>(x: &'a str) {} // one", 'let s = r#"" // "#; // two')).toEqual(["// one", "// two"])
  expect(found("a.gradle", "def a = '//' // one", 'url "https://x" // two')).toEqual(["// one", "// two"])
})

test("shell expansions, quotes and heredocs", () => {
  expect(
    found(
      "a.sh",
      "#!/bin/bash",
      "# one",
      'echo "$#" ${#a[@]} ${a#b} a#b \'# no\' "# no $(cmd "# no")" # two',
      "cat <<EOF",
      "# not a comment",
      "EOF",
      "cat <<-'X' # three",
      "\t# no",
      "\tX",
      "# four",
    ),
  ).toEqual(["# one", "# two", "# three", "# four"])
})

test("YAML scalars keep their hashes, and run scripts are read as shell", () => {
  expect(
    found(
      "a.yml",
      "# one",
      'a: "x # no" # two',
      "b: x#no",
      "c: |",
      "  # text",
      "steps:",
      "  - run: | # three",
      "      # four",
      "      echo '# no'",
      "    name: it's # five",
    ),
  ).toEqual(["# one", "# two", "# three", "# four", "# five"])
})

test("CSS, HTML, TOML, Python and ignore files", () => {
  expect(found("a.css", 'a { background: url(https://x) } /* one */ b { content: "/*" }')).toEqual(["/* one */"])
  expect(found("a.html", "<!-- one --><p>// text</p><style>/* two */</style><script>f() // three", "</script>")).toEqual([
    "<!-- one -->",
    "/* two */",
    "// three",
  ])
  expect(found("a.toml", 'a = "#" # one', "b = '#'")).toEqual(["# one"])
  expect(found("a.py", 's = "#" # one', "'''", "# no", "'''")).toEqual(["# one"])
  expect(found(".gitignore", "# one", "a#b")).toEqual(["# one"])
})

test("files in no known language are not scanned", () => {
  expect(found("a.md", "// x")).toBeUndefined()
})
