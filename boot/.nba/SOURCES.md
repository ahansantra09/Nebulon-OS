# Legacy NBA source assets

This directory retains source media and extracted frames used to build Nebulon Boot Animation (.nba) files. It is not the runtime animation directory.

## Layout

```
boot/.nba/
├── images/
│   └── a.jpg
└── videos/
    └── video/
        ├── video.mp4
        ├── metadata.ini
        └── frames/
            └── frame_0001.png ... frame_0600.png
```

## Per-video rule

Every directory directly under `videos/` represents one source video. Each such directory MUST contain:
- the source video file;
- its own `metadata.ini`;
- its own `frames/` directory containing only frames extracted from that video.

The `metadata.ini` belongs beside the source video, not in a shared parent. It defines at least `frame_count` and `fps`. Do not combine frames from different videos or reuse another video's metadata.

The active format directory `boot/nba/files/` is reserved for finished `.nba` files. Raw video, image and frame inputs stay here.
