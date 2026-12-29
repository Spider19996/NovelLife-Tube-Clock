#ifndef _CLOCK_TIMER_H
#define _CLOCK_TIMER_H

namespace ClockTimer {

class Timer {
public:
	bool expired(unsigned long now) const {
		return now - lastTick >= duration;
	}
	void init(unsigned long now, unsigned long duration) {
		lastTick = now;
		this->duration = duration;
	}

private:
	unsigned long lastTick = 0;
	unsigned long duration = 0;
};

} /* namespace ClockTimer */

#endif
