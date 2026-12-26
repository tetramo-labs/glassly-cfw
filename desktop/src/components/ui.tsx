import type {ReactNode} from "react"

type Preset = "primary" | "secondary" | "destructive"

const PRESETS: Record<Preset, string> = {
  primary: "bg-foreground text-inverse",
  secondary: "bg-surface text-foreground",
  destructive: "bg-destructive text-inverse",
}

export function Button({
  text,
  preset = "secondary",
  compact = false,
  disabled = false,
  autoFocus = false,
  onClick,
}: {
  text: string
  preset?: Preset
  compact?: boolean
  disabled?: boolean
  autoFocus?: boolean
  onClick?: () => void
}) {
  const size = compact ? "px-4 py-1.5 text-[13px]" : "min-h-11 w-full px-4 py-3 text-sm"
  return (
    <button
      type="button"
      disabled={disabled}
      autoFocus={autoFocus}
      onClick={onClick}
      className={`rounded-full border border-border font-medium transition-opacity enabled:hover:opacity-90 enabled:active:opacity-75 disabled:opacity-50 dark:border-transparent ${size} ${PRESETS[preset]}`}>
      {text}
    </button>
  )
}

export function Card({className = "", children}: {className?: string; children: ReactNode}) {
  return <div className={`rounded-2xl border border-card-edge bg-card px-4 shadow-card ${className}`}>{children}</div>
}

export function Group({title, action, children}: {title: string; action?: ReactNode; children: ReactNode}) {
  return (
    <section className="flex flex-col gap-2">
      <div className="flex min-h-8 items-center justify-between">
        <h2 className="text-[15px]">{title}</h2>
        {action}
      </div>
      {children}
    </section>
  )
}

export const cornersAt = (index: number, count: number) => {
  if (count === 1) return "rounded-2xl"
  if (index === 0) return "rounded-t-2xl rounded-b-md"
  return index === count - 1 ? "rounded-t-md rounded-b-2xl" : "rounded-md"
}

export function Dialog({
  title,
  paragraphs,
  confirmText,
  destructive = false,
  cancelText,
  onConfirm,
  onCancel,
}: {
  title: string
  paragraphs: string[]
  confirmText: string
  destructive?: boolean
  cancelText?: string
  onConfirm: () => void
  onCancel?: () => void
}) {
  return (
    <div className="fixed inset-0 z-10 flex items-center justify-center bg-black/40 p-8">
      <div
        role="alertdialog"
        aria-modal="true"
        aria-label={title}
        onKeyDown={(event) => event.key === "Escape" && (onCancel ?? onConfirm)()}
        className="flex max-w-md flex-col gap-4 rounded-3xl border border-card-edge bg-background p-6 shadow-2xl">
        <h2 className="text-lg font-semibold">{title}</h2>
        <div className="flex flex-col gap-3 text-sm text-muted-foreground">
          {paragraphs.map((paragraph) => (
            <p key={paragraph}>{paragraph}</p>
          ))}
        </div>
        <div className="mt-1 flex gap-3">
          {cancelText && <Button autoFocus text={cancelText} onClick={onCancel} />}
          <Button
            autoFocus={!cancelText}
            text={confirmText}
            preset={destructive ? "destructive" : "primary"}
            onClick={onConfirm}
          />
        </div>
      </div>
    </div>
  )
}
