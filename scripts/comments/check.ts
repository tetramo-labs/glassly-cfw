#!/usr/bin/env bun
import {lstatSync, readFileSync, writeFileSync} from "node:fs"
import {join} from "node:path"

import {evidence, generated, notOurs} from "./config"
import {groupComments, judge} from "./policy"
import {removeComments} from "./remove"
import {scanComments, type Comment} from "./scan"

const root = join(import.meta.dir, "../..")
const args = process.argv.slice(2)
const fix = args.includes("--fix")
const paths = args.filter((arg) => !arg.startsWith("--"))

const git = Bun.spawnSync(["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", ...paths], {cwd: root})
if (!git.success) {
  console.error(`Could not list files with git: ${git.stderr.toString().trim()}`)
  process.exit(2)
}

const globs = (patterns: string[]) => {
  const compiled = patterns.map((pattern) => new Bun.Glob(pattern))
  return (path: string) => compiled.some((glob) => glob.match(path))
}
const isSkipped = globs([...notOurs, ...generated, ...evidence])

let count = 0
let fixedFiles = 0
for (const path of new Set(git.stdout.toString().split("\0").filter(Boolean))) {
  if (isSkipped(path)) continue
  const file = join(root, path)
  if (!lstatSync(file, {throwIfNoEntry: false})?.isFile()) continue
  const text = readFileSync(file, "utf8")
  if (text.includes("\0")) continue
  const comments = scanComments(path, text)
  if (!comments?.length) continue

  const remove: Comment[] = []
  for (const group of groupComments(text, comments)) {
    const verdict = judge(text, group)
    if (!verdict) continue
    if (fix && verdict.remove.length) {
      remove.push(...verdict.remove)
      continue
    }
    count++
    const at = verdict.remove[0]?.start ?? group.start
    console.log(`${path}:${text.slice(0, at).split("\n").length}: ${verdict.message}`)
  }
  if (!remove.length) continue
  writeFileSync(file, removeComments(text, remove))
  fixedFiles++
}

if (fix) console.log(`comments: removed from ${fixedFiles} file(s).`)
if (count) {
  console.log(`
comments: ${count} finding(s). bun run comments --fix deletes them. What may stay:
- license headers, and directives a tool reads
- external(<vendor or platform>): <the constraint it forces on this code>, proven true today, with a name from
  scripts/comments/config.ts. When in doubt, delete it.`)
}
if (!fix && !count) console.log("comments: no findings.")
process.exit(count ? 1 : 0)
