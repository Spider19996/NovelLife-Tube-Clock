# MQTT and your own text

Topics start with `clock/<id>`, where `<id>` is the clock's **MQTT ID** from the Info page, such as `A1B2C3novellife`. It doesn't change when you change the hostname.

## Topics

| Topic | Payload |
|---|---|
| `clock/<id>/set/brightness` | 10 to 255 |
| `clock/<id>/set/display` | 0 for the time, 1 the date, 2 the weather |
| `clock/<id>/set/screen_saver` | `ON` or `OFF` |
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
| `clock/<id>/set/weather` | The weather, see [below](#weather). Set the retain flag |
| `clock/<id>/set/weather_hs` | The color of the weather's text and monochrome icons as hue and saturation, like `leds_hs` |
| `clock/<id>/set/weather_value` | Its brightness, 0 to 255 |
| `clock/<id>/set/restart` | Anything. Restarts the clock. Don't set the retain flag. |

Home Assistant shows the topics of the other settings that MQTT can change under the entity's **MQTT INFO**.

The clock publishes its state on `clock/<id>/volatile/state` (power, LEDs, matrix, brightness, display and screen saver) and `clock/<id>/persistent/state` (the settings, without passwords), and `online` or `offline` on `clock/<id>/availability`. It also sends `ON` to `clock/<id>/connected` every 30 seconds.

`power` turns off just the displays and leaves the LEDs as they are. They stay off until they're turned on again, any button is pressed or the clock restarts.

## Weather

The clock doesn't fetch the weather, Home Assistant sends it:

```json
{
  "sent": 1767006000,
  "temp": 5.2,
  "condition": "rainy",
  "days": [["2025-12-29", "rainy", 6, 2], ["2025-12-30", "snowy-rainy", 3, -1]]
}
```

- `sent`: when, as a Unix timestamp. After 3 hours without a new message, the clock no longer shows `temp` and `condition`.
- `temp` and `condition`: how it is now. Both are optional.
- `days`: date, condition, high and low. The clock shows six days from today and keeps up to eight. It picks them by date, so it moves on at midnight by itself.

The conditions are [Home Assistant's](https://www.home-assistant.io/integrations/weather/). A message can have up to 1024 bytes.

This automation sends it. Replace `weather.home` and `<id>`:

```yaml
alias: Weather for the clock
mode: queued
triggers:
  - trigger: homeassistant
    event: start
  - trigger: state
    entity_id: weather.home
  - trigger: time_pattern
    minutes: 0
conditions:
  - condition: template
    value_template: "{{ has_value('weather.home') }}"
actions:
  - action: weather.get_forecasts
    target:
      entity_id: weather.home
    data:
      type: daily
    response_variable: answer
  - action: mqtt.publish
    data:
      topic: clock/<id>/set/weather
      retain: true
      payload: >-
        {% set ns = namespace(days=[]) %}
        {% for day in answer['weather.home'].forecast[:8] %}
        {% set date = (day.datetime | as_datetime | as_local).date().isoformat() %}
        {% set ns.days = ns.days + [[date, day.condition, day.temperature, day.templow]] %}
        {% endfor %}
        {{ {'sent': now().timestamp() | int,
            'temp': state_attr('weather.home', 'temperature'),
            'condition': states('weather.home'),
            'days': ns.days} | to_json }}
```

## Showing your own text

The clock can show up to six characters instead of the time, one on each display, drawn with the clock face's images: digits, `:`, `a` for AM, `p` for PM, and a space or `_` for a blank display. Anything else shows as a blank. Send `clear`, or nothing, to go back to the time.

Over HTTP, for example with curl:

```
curl -d value=12:34 http://<clock>/custom
curl -d value=clear http://<clock>/custom
```

`curl http://<clock>/custom` replies with the text being shown. If the web UI has a login, add it with `-u :<password>`.
