### Changed

- The [estimate of how long a battery lasts](https://shakogegia.github.io/espnow2mqtt/battery#battery-life) says first how long the battery still lasts, if the device reports its level. The text below says how much of the battery goes to the time awake, to deep sleep and to what a battery loses by itself, and how much longer it would last if the device needed less. Only the integration needs the update.
- The estimate counts 3% that a lithium battery loses by itself in a month, not 4%, so some batteries last a month or two longer in it.

### Fixed

- The estimate changes less in the first days of a device, because one long wake doesn't count for all of them any more. A hint says that it still learns.
