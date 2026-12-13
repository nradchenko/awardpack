# SPDX-License-Identifier: GPL-2.0-or-later
#
# Build and test environment for the static musl release binary - not a
# shipped image. The release workflow builds this and compiles awardpack
# inside it; locally: docker build -t awardpack-musl . (once), then
# docker run --rm -v "$PWD:/src" -w /src awardpack-musl sh -c 'make test'
FROM alpine:3.22
RUN apk add --no-cache g++ make file python3
