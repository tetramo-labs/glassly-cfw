import {externals} from "./config"
import type {Comment} from "./scan"

export type Group = {comments: Comment[]; start: number; end: number}

const maxExternalLength = 320

const directive = new RegExp(
  `^(${[
    "(eslint|oxlint)-(disable|enable)",
    "@ts-(expect-error|ignore|nocheck)\\b",
    "(prettier|oxfmt)-ignore",
    "<reference\\s",
    "[#@]__(PURE|NO_SIDE_EFFECTS)__",
    "@vite-ignore",
    "webpack[A-Z]\\w+:",
    "@(jest|vitest)-environment\\b",
    "@refresh\\s",
    "@generated\\s",
    "@jsx",
    "#\\s*sourceMappingURL",
    "swift-tools-version",
    "(swiftlint|swiftformat):",
    "noinspection\\s",
    "shellcheck\\s",
    "syntax=",
    "yaml-language-server:",
    "v?\\d+(\\.\\d+)*$",
    "@(author|category|keybinding|menupath|toolbar|runtime)\\b",
    "noqa\\b",
    "type:\\s*ignore",
    "pragma:",
    "-\\*-.*coding",
    "falls? ?through$",
    "NOLINT",
    "clang-format (on|off)",
  ].join("|")})`,
)

const licenseTerms = /permission is hereby granted|redistribution and use|licensed under/i
const license = new RegExp(`copyright|SPDX-License-Identifier|${licenseTerms.source}`, "i")

const withoutShebang = (text: string) => text.replace(/^#!.*/, "")

const external = /^external\(([^)]+)\): \S/

const bodyOf = (raw: string) =>
  raw
    .replace(/^(\/\*+|<!--|<#)/, "")
    .replace(/(\*+\/|-->|#>)$/, "")
    .split("\n")
    .map((line) => line.replace(/^\s*(\/\/+|#+|\*+(?!\/))?/, "").trim())
    .filter(Boolean)
    .join(" ")

export function groupComments(text: string, comments: Comment[]): Group[] {
  const groups: Group[] = []
  const ownLine = ({start}: Comment) => !text.slice(text.lastIndexOf("\n", start - 1) + 1, start).trim()
  for (const comment of comments) {
    const last = groups.at(-1)
    const gap = last && text.slice(last.end, comment.start)
    if (last && ownLine(comment) && ownLine(last.comments[0]) && /^[ \t]*\n[ \t]*$/.test(gap!)) {
      last.comments.push(comment)
      last.end = comment.end
    } else groups.push({comments: [comment], start: comment.start, end: comment.end})
  }
  return groups
}

type Verdict = {remove: Comment[]; message: string} | undefined

const banned =
  "comments are banned. Delete it; if the code needs explaining, rename, extract or type it, and put the reason for a change in the commit message."

export function judge(text: string, group: Group): Verdict {
  const bodies = group.comments.map(({start, end}) => bodyOf(text.slice(start, end)))
  const marked = external.exec(bodies.join(" "))
  if (marked) {
    if (!externals.includes(marked[1])) {
      return {
        remove: [],
        message: `external(${marked[1]}) names nothing in scripts/comments/config.ts. The exception is only for vendors and platforms we cannot change; if this is one, add it there.`,
      }
    }
    if (bodies.join(" ").length > maxExternalLength) {
      return {remove: [], message: `external comments take at most ${maxExternalLength} characters. State the constraint alone.`}
    }
    return undefined
  }

  const licensed = !withoutShebang(text.slice(0, group.start)).trim() && bodies.some((body) => license.test(body))
  const fullLicense = licensed && bodies.some((body) => licenseTerms.test(body))
  const remove = group.comments.filter((comment, index) => {
    const isLicense = fullLicense || (licensed && license.test(bodies[index]))
    return !directive.test(bodies[index]) && !isLicense
  })
  return remove.length ? {remove, message: banned} : undefined
}
