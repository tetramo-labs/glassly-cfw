import ts from "typescript"

export type Range = {start: number; end: number}
export type Comment = Range & {jsxContainer?: Range}

type Heredoc = {tag: string; indented: boolean}

type Grammar = {
  line?: string[]
  block?: [open: string, close: string][]
  nests?: boolean
  hashNeedsSpace?: boolean
  string?: (text: string, at: number, scanner: Scanner) => number | undefined
  heredoc?: RegExp
}

class Scanner {
  comments: Comment[] = []

  constructor(
    readonly text: string,
    readonly grammar: Grammar,
  ) {}

  code(from: number, close?: string, open?: string): number {
    const {text, grammar} = this
    let depth = 0
    let at = from
    let pending: Heredoc[] = []
    while (at < text.length) {
      if (close && text.startsWith(close, at)) {
        if (depth === 0) return at + close.length
        depth--
        at += close.length
        continue
      }
      if (open && text.startsWith(open, at)) {
        depth++
        at += open.length
        continue
      }
      if (text[at] === "\n" && pending.length) {
        at = skipHeredocs(text, at + 1, pending)
        pending = []
        continue
      }
      const comment = this.commentAt(at)
      if (comment) {
        this.comments.push(comment)
        at = comment.end
        continue
      }
      if (grammar.heredoc) {
        grammar.heredoc.lastIndex = at
        const match = grammar.heredoc.exec(text)
        if (match) {
          pending.push({tag: match.groups!.tag, indented: !!match.groups!.dash})
          at += match[0].length
          continue
        }
      }
      const after = grammar.string?.(text, at, this)
      at = after !== undefined && after > at ? after : at + 1
    }
    return at
  }

  private commentAt(at: number): Comment | undefined {
    const {text, grammar} = this
    for (const [open, close] of grammar.block ?? []) {
      if (!text.startsWith(open, at)) continue
      let depth = 1
      let end = at + open.length
      while (end < text.length && depth > 0) {
        if (text.startsWith(close, end)) {
          depth--
          end += close.length
        } else if (grammar.nests && text.startsWith(open, end)) {
          depth++
          end += open.length
        } else end++
      }
      return {start: at, end}
    }
    for (const mark of grammar.line ?? []) {
      if (!text.startsWith(mark, at)) continue
      if (mark === "#" && grammar.hashNeedsSpace && at > 0 && !/[\s;&|()]/.test(text[at - 1])) continue
      return {start: at, end: lineEnd(text, at)}
    }
    return undefined
  }
}

const lineEnd = (text: string, at: number) => {
  const end = text.indexOf("\n", at)
  return end === -1 ? text.length : end
}

function skipHeredocs(text: string, from: number, heredocs: Heredoc[]) {
  let at = from
  for (const {tag, indented} of heredocs) {
    while (at < text.length) {
      const end = lineEnd(text, at)
      const line = text.slice(at, end)
      at = Math.min(end + 1, text.length)
      if ((indented ? line.trim() : line) === tag) break
    }
  }
  return at - 1
}

type Quote = {
  open: string
  close?: string
  escape?: string
  doubled?: boolean
  interpolation?: [open: string, nestedOpen: string, close: string]
  oneLine?: boolean
}

function quoted(text: string, at: number, scanner: Scanner, quote: Quote): number {
  const close = quote.close ?? quote.open
  let end = at + quote.open.length
  while (end < text.length) {
    if (quote.interpolation && text.startsWith(quote.interpolation[0], end)) {
      end = scanner.code(end + quote.interpolation[0].length, quote.interpolation[2], quote.interpolation[1])
      continue
    }
    if (quote.escape && text.startsWith(quote.escape, end)) {
      end += quote.escape.length + 1
      continue
    }
    if (text.startsWith(close, end)) {
      if (quote.doubled && text.startsWith(close, end + close.length)) {
        end += close.length * 2
        continue
      }
      return end + close.length
    }
    if (quote.oneLine && text[end] === "\n") return end
    end++
  }
  return end
}

const firstQuote =
  (quotes: Quote[]): NonNullable<Grammar["string"]> =>
  (text, at, scanner) => {
    const quote = quotes.find(({open}) => text.startsWith(open, at))
    return quote && quoted(text, at, scanner, quote)
  }

const charLiteral = /'(\\u\{[^}]*\}|\\x[0-9a-fA-F]{2}|\\u[0-9a-fA-F]{4}|\\[^\n]|[^'\\\n]{1,2})'/y
const matchAt = (pattern: RegExp, text: string, at: number) => {
  pattern.lastIndex = at
  return pattern.exec(text)
}

const cComments: Pick<Grammar, "line" | "block"> = {line: ["//"], block: [["/*", "*/"]]}
const double: Quote = {open: '"', escape: "\\", oneLine: true}
const single: Quote = {open: "'", escape: "\\", oneLine: true}

const swift: Grammar = {
  ...cComments,
  nests: true,
  string: (text, at, scanner) => {
    const match = matchAt(/(#*)("""|"|\/(?!\/|\*))/y, text, at)
    if (!match || (match[2] === "/" && !match[1])) return undefined
    const [open, hashes, mark] = match
    if (mark === "/") return quoted(text, at, scanner, {open, close: `/${hashes}`})
    return quoted(text, at, scanner, {
      open,
      close: mark + hashes,
      escape: `\\${hashes}`,
      interpolation: [`\\${hashes}(`, "(", ")"],
      oneLine: mark === '"',
    })
  },
}

const kotlin: Grammar = {
  ...cComments,
  nests: true,
  string: (text, at, scanner) => {
    if (text[at] === "'") return at + (matchAt(charLiteral, text, at)?.[0].length ?? 1)
    return firstQuote([
      {open: '"""', interpolation: ["${", "{", "}"]},
      {...double, interpolation: ["${", "{", "}"]},
    ])(text, at, scanner)
  },
}

const java: Grammar = {...cComments, string: firstQuote([{open: '"""', escape: "\\"}, double, single])}

const groovy: Grammar = {
  ...cComments,
  string: firstQuote([
    {open: '"""', escape: "\\", interpolation: ["${", "{", "}"]},
    {open: "'''", escape: "\\"},
    {...double, interpolation: ["${", "{", "}"]},
    single,
  ]),
}

const c: Grammar = {
  ...cComments,
  string: (text, at, scanner) => {
    const raw = matchAt(/R"([^()\\\s]{0,16})\(/y, text, at)
    if (raw) return quoted(text, at, scanner, {open: raw[0], close: `)${raw[1]}"`})
    if (text[at] === "'" && /[0-9a-fA-F]/.test(text[at - 1] ?? "")) return undefined
    return firstQuote([double, single])(text, at, scanner)
  },
}

const csharp: Grammar = {
  ...cComments,
  string: (text, at, scanner) => {
    const match = matchAt(/(\$@|@\$|\$|@)?("""|")/y, text, at)
    if (!match) return firstQuote([single])(text, at, scanner)
    const [open, prefix = "", mark] = match
    return quoted(text, at, scanner, {
      open,
      close: mark,
      escape: prefix.includes("@") || mark === '"""' ? undefined : "\\",
      doubled: prefix.includes("@"),
      interpolation: prefix.includes("$") ? ["{", "{", "}"] : undefined,
    })
  },
}

const rust: Grammar = {
  ...cComments,
  nests: true,
  string: (text, at, scanner) => {
    const raw = /\w/.test(text[at - 1] ?? "") ? null : matchAt(/b?r(#*)"/y, text, at)
    if (raw) return quoted(text, at, scanner, {open: raw[0], close: `"${raw[1]}`})
    if (text[at] === "'") return at + (matchAt(charLiteral, text, at)?.[0].length ?? 1)
    return firstQuote([{open: '"', escape: "\\"}])(text, at, scanner)
  },
}

const hcl: Grammar = {
  line: ["#", "//"],
  block: [["/*", "*/"]],
  string: firstQuote([{...double, interpolation: ["${", "{", "}"]}]),
  heredoc: /<<(?<dash>-?)(?<tag>\w+)/y,
}

const css: Grammar = {block: [["/*", "*/"]], string: firstQuote([double, single])}
const json: Grammar = {...cComments, string: firstQuote([double])}
const markup: Grammar = {
  block: [["<!--", "-->"]],
  string: firstQuote([{open: "<![CDATA[", close: "]]>"}]),
}

const shell: Grammar = {
  line: ["#"],
  hashNeedsSpace: true,
  heredoc: /<<(?!<)(?<dash>-?)\s*(?<quote>["']?)\\?(?<tag>\w+)\k<quote>/y,
  string: (text, at, scanner) => {
    if (text[at] === "\\") return at + 2
    if (text.startsWith("${", at)) return shellParameter(text, at, scanner)
    if (text.startsWith("<<<", at)) return at + 3
    if (text.startsWith("$'", at)) return quoted(text, at, scanner, {open: "$'", close: "'", escape: "\\"})
    if (text[at] === "'") return quoted(text, at, scanner, {open: "'"})
    if (text[at] === '"') return shellDouble(text, at, scanner)
    return undefined
  },
}

function shellDouble(text: string, at: number, scanner: Scanner) {
  let end = at + 1
  while (end < text.length && text[end] !== '"') {
    if (text[end] === "\\") end += 2
    else if (text.startsWith("${", end)) end = shellParameter(text, end, scanner)
    else if (text.startsWith("$(", end)) end = scanner.code(end + 2, ")", "(")
    else end++
  }
  return end + 1
}

function shellParameter(text: string, at: number, scanner: Scanner): number {
  let end = at + 2
  while (end < text.length && text[end] !== "}") {
    if (text[end] === "\\") end += 2
    else if (text.startsWith("${", end)) end = shellParameter(text, end, scanner)
    else if (text[end] === '"') end = shellDouble(text, end, scanner)
    else end++
  }
  return end + 1
}

const powershell: Grammar = {
  line: ["#"],
  hashNeedsSpace: true,
  block: [["<#", "#>"]],
  string: firstQuote([
    {open: '@"\n', close: '\n"@'},
    {open: "@'\n", close: "\n'@"},
    {open: '"', escape: "`"},
    {open: "'", doubled: true},
  ]),
}

const python: Grammar = {
  line: ["#"],
  string: firstQuote([{open: '"""', escape: "\\"}, {open: "'''", escape: "\\"}, double, single]),
}

const ruby: Grammar = {
  line: ["#"],
  hashNeedsSpace: true,
  string: firstQuote([
    {open: '"', escape: "\\", interpolation: ["#{", "{", "}"]},
    {open: "'", escape: "\\"},
  ]),
  heredoc: /<<(?<dash>[-~]?)(?<quote>["']?)(?<tag>[A-Z_]+)\k<quote>/y,
}

const toml: Grammar = {
  line: ["#"],
  string: firstQuote([{open: '"""', escape: "\\"}, {open: "'''"}, double, {open: "'", oneLine: true}]),
}

const run = (text: string, grammar: Grammar) => {
  const scanner = new Scanner(text, grammar)
  scanner.code(0)
  return scanner.comments
}

const shift = (comments: Comment[], by: number) => comments.map(({start, end}) => ({start: start + by, end: end + by}))

function lineComments(text: string, mark: RegExp): Comment[] {
  const comments: Comment[] = []
  for (let at = 0; at < text.length; at = lineEnd(text, at) + 1) {
    const match = matchAt(mark, text, at)
    if (match) comments.push({start: at + match[0].length - 1, end: lineEnd(text, at)})
  }
  return comments
}

const blockScalar = /^(\s*(?:- +)*)(?:([^\s:#][^:#]*?)\s*:\s+)?(?:[&!][\w-]+\s+)?[|>][+-]?\d?[+-]?\s*(?:#.*)?$/

function yaml(text: string): Comment[] {
  const comments: Comment[] = []
  let quote = ""
  for (let at = 0; at < text.length; ) {
    const end = lineEnd(text, at)
    const line = text.slice(at, end)
    for (let index = 0; index < line.length; index++) {
      const char = line[index]
      if (quote) {
        if (quote === '"' && char === "\\") index++
        else if (char === quote && quote === "'" && line[index + 1] === "'") index++
        else if (char === quote) quote = ""
      } else if ((char === '"' || char === "'") && /(^|[\s,[{(])$/.test(line.slice(0, index))) {
        quote = char
      } else if (char === "#" && /(^|\s)$/.test(line.slice(0, index))) {
        comments.push({start: at + index, end})
        break
      }
    }
    at = end + 1
    const header = quote ? null : blockScalar.exec(line)
    if (!header) continue
    const [, lead, key] = header
    const parentIndent = key ? lead.length : lead.lastIndexOf("-")
    const from = at
    while (at < text.length) {
      const next = text.slice(at, lineEnd(text, at))
      if (next.trim() && next.search(/\S/) <= parentIndent) break
      at = lineEnd(text, at) + 1
    }
    if (key === "run" || key === "filters") comments.push(...shift(run(text.slice(from, at), shell), from))
  }
  return comments
}

function html(text: string): Comment[] {
  const comments: Comment[] = []
  const pattern = /<!--[\s\S]*?-->|<(script|style)\b[^>]*>/gi
  for (let match = pattern.exec(text); match; match = pattern.exec(text)) {
    if (!match[1]) {
      comments.push({start: match.index, end: pattern.lastIndex})
      continue
    }
    const from = pattern.lastIndex
    const close = text.toLowerCase().indexOf(`</${match[1].toLowerCase()}`, from)
    const to = close === -1 ? text.length : close
    const body = text.slice(from, to)
    comments.push(...shift(match[1].toLowerCase() === "style" ? run(body, css) : typescript("inline.js", body), from))
    pattern.lastIndex = to
  }
  return comments
}

const scriptKind = (path: string) => {
  if (/\.tsx$/.test(path)) return ts.ScriptKind.TSX
  if (/\.[cm]?jsx?$/.test(path)) return ts.ScriptKind.JSX
  return ts.ScriptKind.TS
}

const isJsDoc = ({kind}: ts.Node) => kind >= ts.SyntaxKind.FirstJSDocNode && kind <= ts.SyntaxKind.LastJSDocNode

function typescript(path: string, text: string): Comment[] {
  const source = ts.createSourceFile(path, text, ts.ScriptTarget.Latest, true, scriptKind(path))
  const comments: Comment[] = []
  const visit = (node: ts.Node) => {
    if (isJsDoc(node)) return
    const children = node.getChildren(source).filter((child) => !isJsDoc(child))
    if (children.length || node.kind === ts.SyntaxKind.SyntaxList) {
      children.forEach(visit)
      return
    }
    const from = text.startsWith("#!", node.pos) ? lineEnd(text, node.pos) : node.pos
    const found = shift(run(text.slice(from, node.getStart(source, false)), cComments), from)
    const {parent} = node
    const emptyJsx = ts.isJsxExpression(parent) && !parent.expression && node.kind === ts.SyntaxKind.CloseBraceToken
    const jsxContainer = emptyJsx ? {start: parent.getStart(source), end: parent.end} : undefined
    comments.push(...found.map((comment) => ({...comment, jsxContainer})))
  }
  visit(source)
  return comments
}

type Scan = (text: string, path: string) => Comment[]

const byExtension: Record<string, Scan> = {}
const languages: [string, Scan][] = [
  ["ts tsx mts cts js jsx mjs cjs", (text, path) => typescript(path, text)],
  ["swift", (text) => run(text, swift)],
  ["kt kts", (text) => run(text, kotlin)],
  ["java mc proto", (text) => run(text, java)],
  ["gradle", (text) => run(text, groovy)],
  ["c h cc cpp hpp m mm S s inc ld", (text) => run(text, c)],
  ["cs", (text) => run(text, csharp)],
  ["rs", (text) => run(text, rust)],
  ["tf hcl tfvars", (text) => run(text, hcl)],
  ["css", (text) => run(text, css)],
  ["json jsonc", (text) => run(text, json)],
  ["xml plist svg csproj props storyboard entitlements", (text) => run(text, markup)],
  ["html", html],
  ["sh bash zsh", (text) => run(text, shell)],
  ["ps1", (text) => run(text, powershell)],
  ["py", (text) => run(text, python)],
  ["rb podspec", (text) => run(text, ruby)],
  ["toml", (text) => run(text, toml)],
  ["yml yaml", yaml],
  ["pro gitignore dockerignore npmignore npmrc editorconfig gitattributes swiftformat tool-versions jungle", (text) => lineComments(text, /[ \t]*#/y)],
  ["properties", (text) => lineComments(text, /[ \t]*[#!]/y)],
]
for (const [extensions, scan] of languages) for (const extension of extensions.split(" ")) byExtension[extension] = scan

const byName: [RegExp, Scan][] = [
  [/(^|\/)(Dockerfile|[^/]+\.Dockerfile|Caddyfile|CODEOWNERS|_redirects|_headers|_?gitignore)$/, (text) => lineComments(text, /[ \t]*#/y)],
  [/(^|\/)(Gemfile|Fastfile|Appfile|Matchfile|Podfile)$/, (text) => run(text, ruby)],
  [/(^|\/)\.husky\/[^/]+$/, (text) => run(text, shell)],
]

function scannerFor(path: string): Scan | undefined {
  const named = byName.find(([pattern]) => pattern.test(path))
  return named ? named[1] : byExtension[path.match(/\.([^./]+)$/)?.[1] ?? ""]
}

const isShellScript = (text: string) => /^#!.*\b(ba|z)?sh\b/.test(text)

export function scanComments(path: string, text: string): Comment[] | undefined {
  const scan = scannerFor(path) ?? (isShellScript(text) ? (source: string) => run(source, shell) : undefined)
  const comments = scan?.(text, path)
  return comments?.filter(({start}) => !(start === 0 && text.startsWith("#!")))
}
