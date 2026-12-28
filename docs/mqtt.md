# MQTT and your own text

Topics start with `clock/<id>`, where `<id>` is the clock's **MQTT ID** from the Info page, such as `A1B2C3elekstubeips`. It doesn't change when you change the hostname.

## Topics

| Topic | Payload |
|---|---|
| `clock/<id>/set/brightness` | 10 to 255 |
| `clock/<id>/set/display` | 0 for the time, 1 the date, 2 the weather |
| `clock/<id>/set/screen_saver` | `ON` or `OFF` |
| `clock/<id>/set/custom` | Up to six characters to show instead of the time, see [Showing your own text](#showing-your-own-text) |
| `clock/<id>/set/power` | `ON` or `OFF`, for the displays |
| `clock/<id>/set/face_hs` | The clock face's color as hue and saturation, like `leds_hs`. White, such as `0,0`, shows the face as it is |
| `clock/<id>/set/face_tint` | 0 for the face as it is, 1 one color, 2 rainbow, 3 random |
| `clock/<id>/set/leds_state` | `ON` or `OFF` |
| `clock/<id>/set/leds_hs` | Hue from 0 to 360 and saturation from 0 to 100, such as `240,100` |
| `clock/<id>/set/matrix_state` | `ON` or `OFF` |
| `clock/<id>/set/matrix_hs` | Hue and saturation, like `leds_hs` |
| `clock/<id>/set/matrix_value` | The matrix's brightness, 0 to 255 |
| `clock/<id>/set/led_value` | The LEDs' brightness, 0 to 255 |
| `clock/<id>/set/led_pattern` | 0 for dark, 2 constant, 3 rainbow, 4 pulse, 5 breath, 6 aurora |
| `clock/<id>/set/restart` | Anything. Restarts the clock. Don't set the retain flag. |

Every other setting has a topic too, which Home Assistant shows under the entity's **MQTT INFO**, if it has one there.

The clock publishes its state on `clock/<id>/volatile/state` (power, LEDs, matrix, brightness, display, screen saver and custom text) and `clock/<id>/persistent/state` (the settings, without passwords or the API key), and `online` or `offline` on `clock/<id>/availability`. It also sends `ON` to `clock/<id>/connected` every 30 seconds.

`power` turns off just the displays and leaves the LEDs as they are. They stay off until they're turned on again, any button is pressed or the clock restarts.

## Showing your own text

The clock can show up to six characters instead of the time, one on each display, drawn with the clock face's images: digits, `:`, `a` for AM, `p` for PM, and a space or `_` for a blank display. Anything else shows as a blank. Send `clear`, or nothing, to go back to the time.

Over HTTP, for example with curl:

```
curl -d value=12:34 http://<clock>/custom
curl -d value=clear http://<clock>/custom
```

`curl http://<clock>/custom` replies with the text being shown. If the web UI has a login, add it with `--digest -u x:<password>`, where the user can be anything. Over MQTT, publish the text to `clock/<id>/set/custom`, for example with Home Assistant's `mqtt.publish` action, as it has no entity.

## Uploading files over MQTT

| Action | Topic | Payload |
|---|---|---|
| Upload | `clock/<id>/files/upload/<set>/<name>` | The `.tar.gz` file |
| Delete | `clock/<id>/files/delete/<set>/<name>` | Anything, or empty |

`<set>` is `faces` or `weather`. `<name>` is the name without `.tar.gz`: up to 25 characters, without `/`, `\` or `"`. Don't publish these with the retain flag, or the clock will repeat the upload or delete every time it reconnects.

The clock reports the result on `clock/<id>/files/status`:

```json
{"action":"upload","set":"faces","name":"solar","status":"ok"}
```

Instead of `ok`, `status` can be `invalid name`, `unknown set`, `unknown action`, `not a .tar.gz file`, `not enough space`, `could not create file`, `write failed`, `rename failed` or `file not found`.

For example, with Mosquitto's command-line client:

```
mosquitto_pub -h <broker> -u <user> -P <password> \
  -t clock/A1B2C3elekstubeips/files/upload/faces/solar -f solar.tar.gz
```
