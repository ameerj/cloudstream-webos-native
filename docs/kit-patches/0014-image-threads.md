# Kit patch 0014: AppConfig::image_threads, images on worker threads of their own

Applies after 0013. Patch: `0014-image-threads.patch` (app.hpp, app.cpp, docs/AGENT-APP-GUIDE.md).

## Why

The image service ran its downloads and decodes on the app's worker pool (`worker_threads`, 4 in
CSWeb TV) with the app's own jobs: API requests (TMDB runtime and card-year lookups, subtitles), plugin
files written out at start, settings and library saves. A download waits on the network up to the image
timeout, and wsrv.nl (CineStream's image proxy) takes 1-2 s to answer a size it has not cached yet, so
a screenful of posters kept every worker busy. On the LG B6 the player's TMDB runtime lookup, logged
"asking TMDB" at 38.1 s, was answered at 50.5 s (its GET took ~120 ms); once it never came before the
links did.

## What

`AppConfig::image_threads` (default 0: images stay on the worker pool, as before). Above 0 the shell
creates a `WorkerPool` of that many threads for the `ImageService` and shuts it down with the other
pools. The kit's shell already moved its own short jobs to a pool of their own for the same reason
(`shell_pool_`: font search, Luna requests, speech).

## Measured (LG B6, CSWeb TV, image_threads 4)

The TMDB lookup in the workflow (cold launch, Home, search, details, play) is answered 120-180 ms after
it is asked for, warm or with an empty cache (was 8-12 s, or not before the links arrived).
