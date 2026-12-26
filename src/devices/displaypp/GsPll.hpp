#pragma once

// IIgs monitor phase as a signed fraction of the active line width.
// The raster supplies one clock sample per line, including vertical blanking.
class GsPll {
public:
    void reset();
    void set_pal(bool pal);
    void set_hold(bool hold);
    void sample_clock(bool clock16);
    void on_hsync();
    void on_vsync();

    double phase() const { return state_.phase; }
    bool initialized() const { return state_.initialized; }

private:
    struct State {
        bool initialized = false;
        bool previous_clock16 = false;
        double phase = 0;
        int pal_wait = -1;
    };
    State state_;
    State repaint_start_;
    bool pal_ = false;
    bool hold_ = false;
};
