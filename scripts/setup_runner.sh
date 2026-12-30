#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'USAGE'
Registers this Apple Silicon Mac as a GitHub Actions runner for glassly-cfw, in ~/glassly-cfw-runner:

  gh api -X POST repos/tetramo-labs/glassly-cfw/actions/runners/registration-token --jq .token \
    | scripts/setup_runner.sh [--signing]

--signing adds the apple-signing label, which the release build needs. Use it only on a Mac whose other runners share
the signing lock in ~/.ci (tetramote's scripts/runner/install-signing-lock.sh installs it).
Needs Xcode, Homebrew, rustup and bun. Installs uv when it is missing. The runner keeps its own Rust toolchain, because
updating the shared one breaks whatever another runner on the Mac is compiling.
USAGE
}

signing=0
case "${1:-}" in
  '') ;;
  --signing) signing=1 ;;
  *) usage; exit 2 ;;
esac

export PATH="$HOME/.cargo/bin:/opt/homebrew/opt/rustup/bin:$HOME/.bun/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"
for tool in brew rustup bun; do
  command -v "$tool" >/dev/null || { echo "Install $tool first." >&2; exit 1; }
done
command -v uv >/dev/null || HOMEBREW_NO_INSTALL_UPGRADE=1 brew install uv </dev/null

export RUSTUP_HOME="$HOME/glassly-cfw-runner/rustup"
rustup toolchain install stable --profile minimal --component clippy,rustfmt --no-self-update </dev/null

labels=glassly-cfw
if [[ "$signing" -eq 1 ]]; then
  [[ -x "$HOME/.ci/job-started.sh" ]] || { echo "No signing lock in ~/.ci." >&2; exit 1; }
  labels+=,apple-signing
fi

name="glassly-cfw-$(scutil --get LocalHostName | tr '[:upper:]' '[:lower:]')-1"
home="$HOME/glassly-cfw-runner/actions-runner-$name"
mkdir -p "$home"
cd "$home"

if [[ ! -f config.sh ]]; then
  latest="$(curl -fsSLI -o /dev/null -w '%{url_effective}' https://github.com/actions/runner/releases/latest)"
  version="${latest##*/v}"
  curl -fsSL "https://github.com/actions/runner/releases/download/v$version/actions-runner-osx-arm64-$version.tar.gz" | tar xz
fi

if [[ ! -f .runner ]]; then
  read -r token
  ./config.sh --unattended --replace --url https://github.com/tetramo-labs/glassly-cfw --token "$token" \
    --name "$name" --labels "$labels,$name" --work _work
fi

{
  echo "PATH=$PATH"
  echo "RUSTUP_HOME=$RUSTUP_HOME"
  echo "DEVELOPER_DIR=$(xcode-select -p)"
  echo "LANG=en_US.UTF-8"
  if [[ "$signing" -eq 1 ]]; then
    echo "ACTIONS_RUNNER_HOOK_JOB_STARTED=$HOME/.ci/job-started.sh"
    echo "ACTIONS_RUNNER_HOOK_JOB_COMPLETED=$HOME/.ci/job-completed.sh"
  fi
} > .env
echo "$PATH" > .path

[[ -f .service ]] || ./svc.sh install
./svc.sh stop >/dev/null || true
./svc.sh start
