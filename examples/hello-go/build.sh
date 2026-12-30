#!/bin/sh
set -eu
mkdir -p build
GOTOOLCHAIN=local GOTELEMETRY=off GOPROXY=off CGO_ENABLED=0 go build -trimpath -o build/hello-go main.go
cp "$(go env GOROOT)/LICENSE" build/Go-LICENSE
cp "$(go env GOROOT)/PATENTS" build/Go-PATENTS
