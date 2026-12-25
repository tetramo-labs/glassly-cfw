import type {Comment, Range} from "./scan"

const removedLine = "\u0000"

const lineAround = (text: string, {start, end}: Range): Range => {
  const next = text.indexOf("\n", end)
  return {start: text.lastIndexOf("\n", start - 1) + 1, end: next === -1 ? text.length : next}
}

function rangesToCut(text: string, comments: Comment[]): Range[] {
  const cuts: Range[] = []
  for (const {start, end, jsxContainer} of comments.toSorted((a, b) => a.start - b.start)) {
    const next = jsxContainer ?? {start, end}
    const last = cuts.at(-1)
    if (last && next.start <= last.end) last.end = Math.max(last.end, next.end)
    else if (last && /^[ \t]+$/.test(text.slice(last.end, next.start))) last.end = next.end
    else cuts.push({...next})
  }
  return cuts
}

function replacementFor(text: string, cut: Range, before: string, after: string): {text: string; skip: number} {
  if (text.slice(cut.start, cut.end).includes("\n")) return {text: "\n", skip: 0}
  if (/[\w$]$/.test(before) && /^[\w$]/.test(after)) return {text: " ", skip: 0}
  return {text: "", skip: /(^|[\s([{])$/.test(before) && after.startsWith(" ") ? 1 : 0}
}

function collapseBlanks(lines: string[]): string[] {
  const output: string[] = []
  for (let at = 0; at < lines.length; ) {
    let end = at
    while (end < lines.length && (lines[end] === removedLine || !lines[end].trim())) end++
    const gap = lines.slice(at, end)
    if (!gap.includes(removedLine)) {
      output.push(...lines.slice(at, end + 1))
      at = end + 1
      continue
    }
    const previous = output.at(-1)
    const next = lines[end]
    const atEdge =
      previous === undefined || next === undefined || /[{([]$/.test(previous.trimEnd()) || /^\s*[)\]}]/.test(next)
    const longest = Math.max(
      ...gap
        .join("\n")
        .split(removedLine)
        .map((blanks) => blanks.split("\n").filter((_, index, all) => index > 0 && index < all.length - 1).length),
      gap.indexOf(removedLine),
      gap.length - 1 - gap.lastIndexOf(removedLine),
    )
    if (!atEdge) output.push(...Array<string>(longest).fill(""))
    if (next === undefined) output.push("")
    else output.push(next)
    at = end + 1
  }
  return output
}

export function removeComments(text: string, comments: Comment[]): string {
  let output = ""
  let at = 0
  for (const cut of rangesToCut(text, comments)) {
    const line = lineAround(text, cut)
    const before = text.slice(Math.max(line.start, at), cut.start)
    const after = text.slice(cut.end, line.end)
    const alone = line.start >= at && !before.trim() && !after.trim()
    if (alone) {
      output += text.slice(at, line.start) + removedLine
      at = line.end
    } else if (!after.trim()) {
      output += text.slice(at, cut.start).trimEnd()
      at = line.end
    } else {
      const {text: filler, skip} = replacementFor(text, cut, text.slice(at, cut.start), after)
      output += (filler === "\n" ? text.slice(at, cut.start).trimEnd() : text.slice(at, cut.start)) + filler
      at = cut.end + skip
    }
  }
  if (!output) return text
  return collapseBlanks((output + text.slice(at)).split("\n")).join("\n")
}
