import {IconCheck, IconLoader2, IconX} from "@tabler/icons-react"
import {useEffect, useRef} from "react"

import type {Session} from "@/session"

import {Card} from "./ui"

export function FlashProgress({session}: {session: Session}) {
  const {steps, progress, outcome} = session
  const current = useRef<HTMLLIElement>(null)
  useEffect(() => {
    current.current?.scrollIntoView({block: "nearest"})
  }, [steps, outcome])
  const failed = outcome?.tone === "bad"
  return (
    <Card className="flex flex-col gap-3 py-4">
      <ol className="flex max-h-44 flex-col gap-2 overflow-y-auto text-sm">
        {steps.map((step, index) => {
          const last = index === steps.length - 1
          return (
            <li key={`${index}-${step}`} ref={last ? current : null} className="flex items-start gap-3">
              <StepIcon running={last && !outcome} stopped={last && !!outcome && outcome.tone !== "good"} />
              <span className={last && !outcome ? "" : "text-muted-foreground"}>{step}</span>
            </li>
          )
        })}
      </ol>
      <ProgressBar progress={outcome ? (outcome.tone === "good" ? 1 : 0) : progress} failed={failed} />
      {outcome && (
        <div role="status" className="flex flex-col gap-1 text-sm">
          <span className={`font-semibold ${failed ? "text-destructive" : ""}`}>{outcome.title}</span>
          {outcome.detail && <span className="select-text">{outcome.detail}</span>}
        </div>
      )}
    </Card>
  )
}

function StepIcon({running, stopped}: {running: boolean; stopped: boolean}) {
  if (running) {
    return (
      <span className="mt-px shrink-0 overflow-hidden">
        <IconLoader2 size={18} className="animate-spin" />
      </span>
    )
  }
  const Icon = stopped ? IconX : IconCheck
  return <Icon size={18} className="mt-px shrink-0 text-muted-foreground" />
}

function ProgressBar({progress, failed}: {progress: number | null; failed: boolean}) {
  const color = failed ? "bg-destructive" : "bg-foreground"
  return (
    <div
      role="progressbar"
      aria-valuenow={progress === null ? undefined : Math.round(progress * 100)}
      className="h-2 shrink-0 overflow-hidden rounded-full bg-surface dark:bg-background">
      {progress === null ? (
        <div className={`h-full w-1/3 rounded-full ${color} animate-[waiting_1.6s_ease-in-out_infinite]`} />
      ) : (
        <div className={`h-full transition-[width] ${color}`} style={{width: `${Math.round(progress * 100)}%`}} />
      )}
    </div>
  )
}
