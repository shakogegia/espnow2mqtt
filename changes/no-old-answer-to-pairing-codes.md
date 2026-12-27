### Security

- A bridge no longer gives the old kind of answer to a device that pairs with a code. Until now it did if the code had 16 characters or more, and somebody near you who asked during those two minutes could take that answer home and try codes against it. That is harmless with 16 random characters, but not with a long code that is easy to guess. Only a device with firmware from before 0.21.0 and a pairing code notices: before it can pair again, it needs new firmware over a cable. A device that is paired stays paired ([#561](https://github.com/shakogegia/espnow2mqtt/issues/561)).
