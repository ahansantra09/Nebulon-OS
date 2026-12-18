# Legacy NBA assets

This directory is the non-runtime archive for NBA source material and previously generated `.nba` files. The active implementation and single `nba` executable remain under `boot/nba/`.

## Layout

```
boot/.nba/
├── splash_60.nba
├── splash_v2.nba
├── splash_v2_60.nba
├── images/
│   └── a.jpg
├── sources/
│   └── frames/
│       └── .gitkeep
└── videos/
    ├── video.mp4
    └── frames/
        └── video/
            ├── metadata.ini
            └── frame_0001.png ... frame_0600.png
```

## Source layout rule

- `videos/` contains source MP4 files.
- `sources/frames/` is reserved for future standalone source-frame sets and exists even when empty.
- When a source video is introduced, run `nba build <video.mp4> <output.nba>`. The builder creates `videos/frames/<video-basename>/metadata.ini` with the source filename, frame count and FPS, then extracts PNG frames directly into that folder. The source name, metadata frame count/FPS and extracted PNG count must match the MP4; mismatches fail closed.
- Finished or historical `.nba` files are kept at this legacy root, not in the active `boot/nba/files/` output directory.

The active Makefile may regenerate a splash into `boot/nba/files/` during a build. That generated output is build output; the checked-in historical assets remain archived here.