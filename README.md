# NovelLife Tube Clock: a personal, limited fork of EleksTubeIPS

> [!WARNING]
> **You almost certainly want [judge2005's EleksTubeIPS](https://github.com/judge2005/EleksTubeIPS) instead of this.** It's the original firmware, it's maintained, and it supports many more clocks.
>
> This is a heavily restricted custom fork for one clock. It's only built for and used on the **NovelLife with six buttons**, not the NovelLife SE, and won't work on others.

* There are no releases, no installer and no support.
* It has no code for upgrading from other versions, so installing it can reset the clock's settings.
* Features can change or disappear at any time.

## Installation

For any clock, including the NovelLife, use judge2005's [installation page](https://judge2005.github.io/EleksTubeIPS/). It installs the original firmware, not this fork.

To build this fork yourself, for a NovelLife with six buttons, use [PlatformIO](https://platformio.org/):

```
pio run -e novellife
```

## Features of This Firmware

This firmware uses the WiFi support that your clock already has to sync the time with the internet and to provide an easy way to configure the clock and change the display:

* It can display the time, the date, a weather forecast or a slideshow.
* It synchronizes the time with NTP so it is very accurate.
* It automatically handles timezone and DST conversions.
* All clock configurarion is done using a web interface.
  * Set the timezone information
  * Set the hours the clock is on
  * Switch between a six digit clock showing seconds and a four digit AM/PM display
  * Enable/disable leading zeros
  * Switch the display between time, date, weather and a slideshow
  * Set the date format, for the clock and the weather
  * Set the backlight effects and colors
  * Upload, delete and select the images used for the clock display
  * Color the clock face in one color, a rainbow or random colors, so one white face does for every color
  * Configure the weather forecast
  * Upload, delete and select the icons used for the weather display
  * Upload, delete and select images for slide show mode
  * Back up the settings to a file and restore them, even on a new clock over its access point
  * Change the language of the web UI and the displays with a [language file](languages), such as German
* Clock faces and weather icons can be selected using the buttons.
* You can switch between time, date, weather and slide show using the buttons, and choose what each button does when it's pressed, held or pressed twice.
* You can automatically cycle through display modes.
* It has a screen saver.
* There is also a tool to convert images in to a format that can be displayed on the clock
* It can connect to a MQTT broker, primarily to allow use of movement and luminance sensors, setting a custom display value and controlling all aspects of the clock - including uploading image packs. See the [User Guide](docs/user-guide.md#mqtt-and-home-assistant) for details.
* You can also set custom display values using curl

This image shows the clock running in 4 digit mode with weather forecast

![Captive Portal](docs/original.jpg)

This shows a weather forecast using colored icons:

![Captive Portal](docs/weather_display.jpg)

This shows the digital rain screen saver:

![Captive Portal](docs/matrix.jpg)

## Documentation

This fork's own [User Guide](docs/user-guide.md) describes its settings. The rest is in [the original firmware's wiki](https://github.com/judge2005/EleksTubeIPS/wiki "wiki"), which doesn't always match this fork.

* [Image Collections](https://github.com/judge2005/EleksTubeIPS/wiki/Image-Collections) tells you how to prepare new clock faces and weather icon sets so that they can be uploaded to the clock and used.
* [Hardware Modification](https://github.com/judge2005/EleksTubeIPS/wiki/Hardware-Modification) details a mod that you might want to make to your clock, but only if you are comfortable wielding a soldering iron.

## Credits

This is based on [EleksTubeIPS by judge2005](https://github.com/judge2005/EleksTubeIPS), who wrote the firmware, with some parts from [kedube's fork](https://github.com/kedube/EleksTubeIPS).

[Original documentation and software from EleksMaker.](https://wiki.eleksmaker.com/doku.php?id=ips)

This code wouldn't exist without the work done by the people on [this reddit discussion](https://www.reddit.com/r/arduino/comments/mq5td9/hacking_the_elekstube_ips_clock_anyone_tried_it/).
