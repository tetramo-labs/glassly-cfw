import {IconChevronRight} from "@tabler/icons-react"
import {useEffect, useRef, useState} from "react"

import type {TranscriptLine} from "@/session"

export function Log({transcript}: {transcript: TranscriptLine[]}) {
  const [open, setOpen] = useState(false)
  const lines = useRef<HTMLPreElement>(null)

  useEffect(() => {
    if (lines.current) lines.current.scrollTop = lines.current.scrollHeight
  }, [open, transcript])

  return (
    <section className="flex flex-col gap-2">
      <button
        type="button"
        aria-expanded={open}
        onClick={() => setOpen(!open)}
        className="flex items-center gap-1 self-start text-[15px]">
        <IconChevronRight size={18} className={`transition-transform ${open ? "rotate-90" : ""}`} />
        Log
      </button>
      {open && (
        <pre
          ref={lines}
          className="max-h-64 overflow-y-auto rounded-2xl border border-card-edge bg-card p-4 font-mono text-xs whitespace-pre-wrap select-text">
          {transcript.map(([, , text]) => text).join("\n")}
        </pre>
      )}
    </section>
  )
}
