[CmdletBinding()]
param(
    [switch]$VerifyOnly
)

$ErrorActionPreference = 'Stop'
$fixtureRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$lockPath = Join-Path $fixtureRoot 'toolchain.lock.json'
$lock = Get-Content -Raw $lockPath | ConvertFrom-Json
$image = [string]$lock.container.reference

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    throw 'Docker is not available. Install/enable Docker separately; this script never installs a toolchain.'
}

# Never make the build invocation silently pull a new image.  The explicitly
# digest-pinned pull command is intentionally left to the operator/reviewer.
& docker image inspect $image *> $null
if ($LASTEXITCODE -ne 0) {
    throw "Pinned image is not local: $image`nReview then acquire it explicitly with: docker pull $image"
}

$mount = (Resolve-Path $fixtureRoot).Path
if ($VerifyOnly) {
    Push-Location $fixtureRoot
    try {
        & python .\verify_fixtures.py --self-test --fixture-dir . --artifact-dir out
        if ($LASTEXITCODE -ne 0) { throw "Fixture verifier mutation self-tests failed with exit code $LASTEXITCODE." }
        & python .\verify_fixtures.py --fixture-dir . --artifact-dir out `
            --toolchain-lock toolchain.lock.json --manifest out\fixtures.manifest.json
    } finally {
        Pop-Location
    }
} else {
    & docker run --rm --mount "type=bind,src=$mount,dst=/work" -w /work $image `
        sh -c 'make clean all'
    if ($LASTEXITCODE -ne 0) { throw "Pinned PSPDEV fixture compile failed with exit code $LASTEXITCODE." }
    Push-Location $fixtureRoot
    try {
        & python .\verify_fixtures.py --fixture-dir . --artifact-dir out `
            --toolchain-lock toolchain.lock.json --write-manifest out\fixtures.manifest.json
        if ($LASTEXITCODE -eq 0) {
            & python .\verify_fixtures.py --fixture-dir . --artifact-dir out `
                --toolchain-lock toolchain.lock.json --manifest out\fixtures.manifest.json
        }
    } finally {
        Pop-Location
    }
}
if ($LASTEXITCODE -ne 0) {
    throw "Pinned PSPDEV fixture build failed with exit code $LASTEXITCODE."
}
