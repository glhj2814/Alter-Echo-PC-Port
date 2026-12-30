// The Modern camera's rules, without any of the game's memory: how it turns, follows, meets walls, turns in behind the
// player and frames a fight. src/game/camera.cpp feeds it; tests/orbit_camera_test.cpp tries it alone.
//
// Credit: the rules and most of the numbers come from our Mark of Kri port (mok_modern_camera_core.h, class Rig). The
// lengths are scaled from its hero, 2.5 high with the camera 6.42 behind him, to this game's, about 70 high with the
// camera 100 behind; walls are met by one thick ray of this game's own instead of five thin ones.
//
// Angles are radians and grow to the left, atan2(x, z), as in both games. The yaw is where the camera stands, seen from
// the player. Every motion is an exact function of time: the same path at any frame rate.
#pragma once
#include <algorithm>
#include <cmath>

namespace orbit {

constexpr double kPi = 3.14159265358979;
constexpr double Rad(double degrees) { return degrees * (kPi / 180); }

struct V3 {
    double x = 0, y = 0, z = 0;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Flat(V3 a) { return std::hypot(a.x, a.z); }
inline double Length(V3 a) { return std::hypot(a.x, a.y, a.z); }
inline V3 Direction(double yaw, double pitch) {
    return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
}
inline double Wrap(double a) { return std::remainder(a, 2 * kPi); }
// the share of the way covered in dt
inline double Part(double dt, double tau) { return 1 - std::exp(-dt / tau); }

// The right stick to a fraction of full speed: nothing in the dead zone, then the travel to the power of 1.6
inline double StickCurve(double tilt, double zone) {
    constexpr double kEdge = 0.98;  // a worn stick still gets there
    return tilt <= zone ? 0 : std::pow(std::min((tilt - zone) / (kEdge - zone), 1.0), 1.6);
}

struct In {
    double dt = 1.0 / 60;  // real seconds, in slow motion too
    V3 pivot;              // the point at the player the camera turns around and looks at
    double facing = 0;     // where the player faces
    double speed = 0;      // how fast the player goes by itself, units a second
    // taking over: from the picture at `eye` looking at `to`, to `yaw` and `pitch`. Without `blend` it is a cut
    bool seed = false, blend = false;
    V3 eye, to;
    double yaw = 0, pitch = 0;
    // the player or a script wants it at this yaw, at the usual pitch
    bool center = false;
    double center_yaw = 0;
    double stick_x = 0, stick_y = 0;  // right and up, after the curve, times the speed options
    double mouse_x = 0, mouse_y = 0;  // right and up, an angle: all of it in this picture
    bool fight = false;
    V3 target;            // the enemy in the fight
    bool leaving = false;  // the player runs away from him: then the camera does not turn back to him
    double distance = 100, rest = Rad(11);  // the usual place behind the player
};
struct Out {
    V3 eye, to;
};

class Rig {
public:
    static constexpr double kYawSpeed = Rad(200), kPitchSpeed = Rad(120);  // a second at full stick
    static constexpr double kLowest = Rad(-20), kHighest = Rad(60);
    static constexpr double kPickUp = 0.045, kStop = 0.030;  // time constants of the stick
    static constexpr double kFollow = 0.060, kFollowUp = 0.120;  // and of the pivot
    static constexpr double kBlend = 0.45;

    double Yaw() const { return yaw_; }
    double Pitch() const { return pitch_; }
    double YawRate() const { return yaw_rate_; }
    double Reach() const { return reach_; }
    double Idle() const { return idle_; }
    V3 Pivot() const { return pivot_; }

    // sweep(from, to, free) -> true when something solid is in between, and how far from `from` the camera is still
    // clear of it, the near edges of the picture included
    template <typename Sweep>
    Out Step(const In& in, Sweep&& sweep) {
        const double dt = std::clamp(in.dt, 0.0, 0.1);
        if (!live_ || in.seed) Seed(in);
        else Follow(in, dt, sweep);
        Turn(in, dt);
        Frame(in, dt);

        // from another camera it goes around the player, not across
        blend_ = std::min(1.0, blend_ + dt / kBlend);
        const double s = blend_ * blend_ * (3 - 2 * blend_);
        const double yaw = yaw_ - Wrap(yaw_ - from_yaw_) * (1 - s), pitch = pitch_ + (from_pitch_ - pitch_) * (1 - s);
        const double distance = distance_ + (from_distance_ - distance_) * (1 - s);
        const V3 shift = shift_ * s, ideal = shift + Direction(yaw, pitch) * distance;
        const double full = std::max(Length(ideal), 1e-3), share = Walls(ideal, full, yaw, pitch, distance, shift, dt, sweep) / full;
        V3 eye = pivot_ + ideal * share;
        // With a wall at his back it would end up in the player's head: it goes over him and looks down instead
        const double over = 40 * std::clamp(1 - full * share / 45, 0.0, 1.0) * std::cos(pitch);
        lift_ += (over - lift_) * Part(dt, 0.12);
        if (lift_ > 0.1) {
            double free;
            if (sweep(eye, eye + V3{0, lift_, 0}, free)) lift_ = std::clamp(free, 0.0, lift_);
            eye.y += lift_;
        }
        return {eye, pivot_ + shift * share + from_to_ * (1 - s)};
    }

private:
    void Seed(const In& in) {
        *this = Rig{};
        live_ = true;
        pivot_ = raw_ = in.pivot;
        yaw_ = in.yaw;
        pitch_ = std::clamp(in.pitch, kLowest, kHighest);
        distance_ = in.distance;
        if (!in.blend) return;
        blend_ = 0;
        V3 arm = in.eye - in.pivot;
        from_distance_ = Length(arm);
        if (from_distance_ < 25) arm = in.eye - in.to;  // inside the player: where it looks says more
        from_yaw_ = Flat(arm) > 1e-3 ? std::atan2(arm.x, arm.z) : yaw_;
        from_pitch_ = std::atan2(arm.y, std::max(Flat(arm), 1e-3));
        from_to_ = in.to - in.pivot;
    }

    // Takes the jolts of steps, stairs and attacks out without letting the player run away
    template <typename Sweep>
    void Follow(const In& in, double dt, Sweep& sweep) {
        const V3 was = raw_;
        raw_ = in.pivot;
        if (Length(raw_ - pivot_) > 112 && Length(raw_ - was) > 56) {  // put somewhere else
            pivot_ = raw_;
            return;
        }
        // exact for a player who moved evenly since the last picture, so a low frame rate lags no more than a high one
        auto lag = [dt](double& at, double from, double to, double tau) {
            if (dt <= 0) return;
            const double slope = (to - from) / dt * tau;
            at = to - slope + (at - from + slope) * std::exp(-dt / tau);
        };
        lag(pivot_.x, was.x, raw_.x, kFollow);
        lag(pivot_.y, was.y, raw_.y, kFollowUp);
        lag(pivot_.z, was.z, raw_.z, kFollow);
        // never behind a wall or a ceiling the player has just gone round
        const V3 back = pivot_ - raw_;
        double free;
        if (const double length = Length(back); length > 1 && sweep(raw_, pivot_, free))
            pivot_ = raw_ + back * (std::clamp(free, 0.0, length) / length);
    }

    // a speed on its way to another, and the angle turned meanwhile
    static double Ease(double& rate, double want, double dt) {
        const double tau = std::abs(want) > std::abs(rate) || want * rate < 0 ? kPickUp : kStop, left = std::exp(-dt / tau);
        const double angle = want * dt + (rate - want) * tau * (1 - left);
        rate = want + (rate - want) * left;
        if (want == 0 && std::abs(rate) < Rad(0.5)) rate = 0;
        return angle;
    }

    void Turn(const In& in, double dt) {
        const bool stick = in.stick_x || in.stick_y, mouse = in.mouse_x || in.mouse_y;
        yaw_ -= Ease(yaw_rate_, in.stick_x * kYawSpeed, dt);
        const double pitch = pitch_ - Ease(pitch_rate_, in.stick_y * kPitchSpeed, dt);
        pitch_ = std::clamp(pitch, kLowest, kHighest);
        if (pitch != pitch_) pitch_rate_ = 0;
        if (mouse) {  // the start of a running blend turns along, so that the blend does not hold it back
            const double to = std::clamp(pitch_ - in.mouse_y, kLowest, kHighest);
            from_pitch_ += to - pitch_;
            pitch_ = to;
            yaw_ -= in.mouse_x;
            from_yaw_ -= in.mouse_x;
            by_mouse_ = true;
        } else if (stick) {
            by_mouse_ = false;
        }
        if (in.center) centering_ = true, center_ = in.center_yaw, by_mouse_ = false;
        peace_ = in.fight ? 0 : peace_ + dt;
        if (stick || mouse) {
            idle_ = turn_in_ = assist_rate_ = 0;
            centering_ = assist_ = false;
        } else if (centering_) {
            const double part = Part(dt, 0.09), left = Wrap(center_ - yaw_);
            yaw_ += left * part;
            pitch_ += (in.rest - pitch_) * part;
            centering_ = std::abs(left) > Rad(0.1) || std::abs(in.rest - pitch_) > Rad(0.1);
            idle_ = turn_in_ = 0;
        } else {
            idle_ += dt;
            if (in.fight) turn_in_ = 0, KeepTarget(in, dt);
            else assist_ = false, assist_rate_ = 0, TurnIn(in, dt);
        }
        yaw_ = Wrap(yaw_);
    }

    // Behind the player again: only while he moves, and least when he runs at the camera, where a full swing would turn
    // his way around (he moves as the camera looks). Never after the mouse: one at rest means it is to stay as it is
    void TurnIn(const In& in, double dt) {
        const bool wanted = !by_mouse_ && idle_ > 1.2 && peace_ > 3 && in.speed > 42;
        turn_in_ = std::clamp(turn_in_ + (wanted ? dt / 0.8 : -dt / 0.25), 0.0, 1.0);
        if (turn_in_ <= 0) return;
        const double left = Wrap(in.facing + kPi - yaw_), away = std::abs(left);
        const double rate = std::min(Rad(50) * std::sin(away), away * 1.5) * turn_in_;
        yaw_ += std::copysign(std::min(rate * dt, away), left);
        const double up = in.rest - pitch_;
        pitch_ += std::copysign(std::min(Rad(12) * turn_in_ * dt, std::abs(up)), up);
    }

    // A fight: turns only when the enemy is about to leave the picture, and stops when he is well inside
    void KeepTarget(const In& in, double dt) {
        const V3 to = in.target - (pivot_ + Direction(yaw_, pitch_) * distance_);
        const double left = Wrap(std::atan2(to.x, to.z) - (yaw_ + kPi)), away = std::abs(left);
        if (idle_ > (by_mouse_ ? 1.5 : 0.8) && away > Rad(36)) assist_ = true;
        if (away < Rad(23) || in.leaving) assist_ = false;
        const double want = assist_ ? std::copysign(std::min(Rad(80), (away - Rad(16)) * 3), left) : 0;
        assist_rate_ += (want - assist_rate_) * Part(dt, 0.15);
        yaw_ += assist_rate_ * dt;
    }

    void Frame(const In& in, double dt) {
        V3 shift;
        double distance = in.distance;
        if (in.fight) {  // looks a little towards the enemy, and stands back from a far one
            const V3 to = in.target - pivot_;
            shift = to * 0.3;
            if (const double flat = Flat(shift); flat > 20) shift.x *= 20 / flat, shift.z *= 20 / flat;
            shift.y = std::clamp(shift.y, -12.0, 12.0);
            distance = std::clamp(distance + (Length(to) - 84) * 0.2, distance, distance * 1.25);
        }
        distance_ += (distance - distance_) * Part(dt, 0.4);
        shift_ = shift_ + (shift - shift_) * Part(dt, 0.35);
    }

    template <typename Sweep>
    double Free(V3 arm, double full, Sweep& sweep) const {
        double free;
        return sweep(pivot_, pivot_ + arm, free) ? std::clamp(free, std::min(kLeast, full), full) : full;
    }

    // How far out it may stand. In at once when something is in the way, a little before that when the stick swings it
    // into a wall, and slowly out again
    template <typename Sweep>
    double Walls(V3 ideal, double full, double yaw, double pitch, double distance, V3 shift, double dt, Sweep& sweep) {
        const double hard = Free(ideal, full, sweep);
        double soon = hard;
        if (std::abs(yaw_rate_) > Rad(15) || std::abs(pitch_rate_) > Rad(15)) {
            constexpr double kAhead = 0.15;
            const double p = std::clamp(pitch - pitch_rate_ * kAhead, kLowest, kHighest);
            soon = std::min(hard, Free(shift + Direction(yaw - yaw_rate_ * kAhead, p) * distance, full, sweep));
        }
        if (soon < full && !blocked_) blocked_ = true, reach_ = reach_ > 0 ? std::min(reach_, full) : full;
        if (!blocked_) return reach_ = full;
        if (soon < reach_) {
            wait_ = 0.15;
            reach_ += (soon - reach_) * Part(dt, 0.06);
        } else {
            const double late = std::max(0.0, dt - wait_);
            wait_ = std::max(0.0, wait_ - dt);
            reach_ += (soon - reach_) * Part(late, 0.35);
            if (soon >= full && full - reach_ < 0.5) blocked_ = false;
        }
        return reach_ = std::min(reach_, hard);
    }

    static constexpr double kLeast = 2;  // a wall at the player's back: the camera may come this near

    bool live_ = false;
    V3 pivot_, raw_, shift_;
    double yaw_ = 0, pitch_ = 0, distance_ = 100;  // where the player wants it
    double yaw_rate_ = 0, pitch_rate_ = 0;
    double idle_ = 0, peace_ = 10, turn_in_ = 0, assist_rate_ = 0;
    bool assist_ = false, by_mouse_ = false, centering_ = false;
    double center_ = 0;
    double blend_ = 1, from_yaw_ = 0, from_pitch_ = 0, from_distance_ = 0;
    V3 from_to_;
    bool blocked_ = false;
    double reach_ = 0, wait_ = 0, lift_ = 0;
};

}  // namespace orbit
