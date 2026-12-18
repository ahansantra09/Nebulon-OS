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
            └── frame_000001.png ... frame_000600.png
```

## Source layout rule

- `sources/` is reserved for source inputs.
- `sources/frames/` exists now, even when no source video has been added yet.
- When a source video is introduced, run `nba build <video.mp4> <output.nba>`. The builder creates `videos/frames/<video-basename>/metadata.ini` and extracts PNG frames directly into that folder. Metadata frame count/FPS and extracted PNG count must match the source MP4; mismatches fail closed.
- Finished or historical `.nba` files are kept at this legacy root, not in the active `boot/nba/files/` output directory.

The active Makefile may regenerate a splash into `boot/nba/files/` during a build. That generated output is build output; the checked-in historical assets remain archived here.