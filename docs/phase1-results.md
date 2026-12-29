# Prototype results

The Python prototype compared YuNet detection and SFace recognition on the reference Syntek camera. The IR emitter alternated between illuminated and dark frames. Processing illuminated frames produced about 7.5 usable frames per second. Detection and embedding took approximately 16–20 ms per frame on the test system. See the [hardware measurements](hardware.md).

A phone displaying a face passed the RGB trial. The IR detector found no face in the same presentation. This observation covers one display and one camera. The project requires IR for authentication. Extreme head turns reduced recognition reliability, motivating guided enrollment and a pose check.

The trial used a provisional cosine threshold of 0.70 and two positive votes in three eligible frames. Production thresholds, accuracy across participants, printed-photo resistance and replay resistance remain unverified. Keep participant-level measurements private and report aggregate counts from held-out sessions. See the [evaluation procedure](../prototype/README.md) and [rollout checks](integration/README.md).
