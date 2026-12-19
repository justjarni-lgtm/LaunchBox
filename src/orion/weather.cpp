// ORION Media Center - Weather over the player's background picture: snow, rain, fireflies.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "orion/weather.hpp"

#include <algorithm>
#include <cmath>

namespace hui::orion
{

namespace
{

using gfx::Color;

constexpr float kWidth = gfx::kVirtualWidth;
constexpr float kHeight = gfx::kVirtualHeight;
// Particles leave by an edge and come back by the opposite one this far
// outside the screen, so none pops in or out where it can be seen.
constexpr float kMargin = 80.0f;
// Reduced motion keeps the weather on screen but nearly at rest.
constexpr float kStillSpeed = 1.0f / 6.0f;

// Rain falls slanted, as if a light wind came from the left.
constexpr float kRainSlant = 0.16f;

// Snow in three bands of depth, as a camera sees it: specks far away,
// crystals in the middle that turn as they fall, and flakes so near they
// are out of focus, large soft discs.
constexpr float kCrystalFrom = 0.55f;
constexpr float kBlurFrom = 0.88f;

} // namespace

int Weather::count(Kind kind)
{
    switch (kind)
    {
    case Kind::snow:
        return 200;
    case Kind::rain:
    case Kind::sandstorm:
        return 200;
    case Kind::matrix:
        return 92;
    case Kind::fireflies:
        return 42;
    case Kind::fire:
        return 54;
    case Kind::clouds:
        return 9;
    default:
        break;
    }
    return 0;
}

float Weather::random()
{
    // xorshift32: the same weather every run, which keeps PC pictures and
    // tests stable; nobody can tell one snowfall from another.
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return static_cast<float>(seed_ >> 8) / static_cast<float>(1u << 24);
}

void Weather::scatter(Particle &particle, bool anywhere)
{
    particle.depth = random();
    particle.phase = random() * 6.2831853f;
    particle.x = -kMargin + random() * (kWidth + 2.0f * kMargin);
    if (anywhere || kind_ == Kind::fireflies)
        particle.y = -kMargin + random() * (kHeight + 2.0f * kMargin);
    else
        particle.y = -kMargin * random(); // back in at the top
}

void Weather::set_kind(Kind kind)
{
    if (kind == kind_)
        return;
    kind_ = kind;
    particles_.assign(static_cast<std::size_t>(count(kind)), Particle{});
    for (Particle &particle : particles_)
        scatter(particle, true);
}

void Weather::update(float dt, bool still)
{
    still_ = still;
    if (kind_ == Kind::none)
        return;
    dt = std::clamp(dt, 0.0f, 0.1f) * (still ? kStillSpeed : 1.0f);
    clock_ += dt;
    for (Particle &p : particles_)
    {
        const float d = p.depth;
        switch (kind_)
        {
        case Kind::snow:
        {
            // A wind that rises and dies away carries every flake the same
            // way, nearer ones more; each flutters and slows on its own.
            const float wind = std::sin(clock_ * 0.07f) * 22.0f + std::sin(clock_ * 0.23f) * 9.0f;
            const float flutter = std::sin(clock_ * (1.1f + 0.6f * d) + p.phase * 3.0f);
            p.y += (30.0f + 96.0f * d) * (0.85f + 0.25f * flutter) * dt;
            p.x += (wind * (0.4f + 0.6f * d) + 6.0f + 10.0f * flutter * d) * dt;
            break;
        }
        case Kind::rain:
        {
            const float fall = (1100.0f + 900.0f * d) * dt;
            p.y += fall;
            p.x += fall * kRainSlant;
            break;
        }
        case Kind::fireflies:
            // A slow wander: two sines per axis at speeds of their own.
            p.x += (std::sin(clock_ * 0.31f + p.phase) * 18.0f +
                    std::sin(clock_ * 0.77f + p.phase * 2.1f) * 9.0f) *
                   dt;
            p.y += (std::cos(clock_ * 0.27f + p.phase * 1.3f) * 14.0f +
                    std::sin(clock_ * 0.63f + p.phase) * 7.0f - 3.0f) *
                   dt;
            break;
        case Kind::clouds:
            p.x += (8.0f + d * 18.0f) * dt;
            break;
        case Kind::fire:
            p.y -= (45.0f + d * 120.0f) * dt;
            p.x += std::sin(clock_ * 2.0f + p.phase) * 24.0f * dt;
            break;
        case Kind::sandstorm:
            p.x += (350.0f + 610.0f * d) * dt;
            p.y += std::sin(p.phase + clock_ * 3.5f) * 24.0f * dt;
            break;
        case Kind::matrix:
            p.y += (95.0f + 620.0f * d) * dt;
            break;
        case Kind::fireworks:
        case Kind::police:
        case Kind::lightning:
        case Kind::rainbow:
        case Kind::none:
            break;
        }
        if (p.y > kHeight + kMargin || p.x > kWidth + kMargin)
        {
            if (kind_ == Kind::fireflies)
            {
                p.x = std::fmod(p.x + kMargin, kWidth + 2.0f * kMargin) - kMargin;
                p.y = std::fmod(p.y + kMargin, kHeight + 2.0f * kMargin) - kMargin;
            }
            else
                scatter(p, false);
        }
        else if (p.x < -kMargin)
            p.x += kWidth + 2.0f * kMargin;
        else if (p.y < -kMargin)
            p.y += kHeight + 2.0f * kMargin;
    }
}

void Weather::draw(gfx::DrawList &list) const
{
    if (kind_ == Kind::lightning && !still_)
    {
        const float phase = std::fmod(clock_, 6.7f);
        const float intensity = std::max(0.0f, 1.0f - phase * 3.5f);
        if (intensity > 0.0f)
        {
            constexpr float x[] = {1080, 1140, 1090, 1205, 1165, 1278};
            for (int i = 1; i < 6; ++i)
                list.line(x[i - 1], (i - 1) * 65.0f, x[i], i * 65.0f, 4,
                          Color::rgb(0xb5e5ff, intensity * 0.7f));
        }
    }
    if (kind_ == Kind::rainbow)
    {
        constexpr std::uint32_t bands[] = {0xff5f65, 0xffb44d, 0xffe771,
                                           0x74d6aa, 0x7298ff, 0xba8bff};
        const float shift = still_ ? 0.0f : std::sin(clock_ * 0.25f) * 25.0f;
        for (int i = 0; i < 6; ++i)
            list.arc(1480 + shift, 650, 525 - i * 13, 12, -3.0f, -0.12f,
                     Color::rgb(bands[i], 0.24f));
    }
    if (kind_ == Kind::fireworks)
    {
        constexpr float centers[][2] = {{450, 235}, {1420, 210}, {1050, 390}};
        constexpr std::uint32_t colors[] = {0xf58bff, 0x63d8ff, 0xffcf74};
        for (int burst = 0; burst < 3; ++burst)
        {
            const float phase = still_ ? 0.48f : std::fmod(clock_ * 0.43f + burst * 0.33f, 1.0f);
            const float radius = phase * (148.0f + burst * 38.0f);
            const auto ink = Color::rgb(colors[burst], (1.0f - phase) * 0.76f);
            for (int spark = 0; spark < 20; ++spark)
            {
                const float angle = spark * 0.314159f + burst;
                const float dx = std::cos(angle) * radius;
                const float dy = std::sin(angle) * radius;
                const float x = centers[burst][0];
                const float y = centers[burst][1] + phase * phase * 50.0f;
                list.line(x + dx * 0.82f, y + dy * 0.82f, x + dx, y + dy, 2.5f, ink);
            }
        }
    }
    if (kind_ == Kind::police)
    {
        const float wave = still_ ? 0.0f : std::sin(clock_ * 5.6f);
        list.glow({-230, 120, 690, 850}, 80, 130, Color::rgb(0xff2748, 0.13f + 0.10f * wave));
        list.glow({1460, 120, 690, 850}, 80, 130, Color::rgb(0x277eff, 0.13f - 0.10f * wave));
    }
    const float sway_amount = still_ ? 0.0f : 1.0f;
    for (const Particle &p : particles_)
    {
        const float d = p.depth;
        switch (kind_)
        {
        case Kind::snow:
        {
            const float x =
                p.x + std::sin(clock_ * (0.6f + 0.5f * d) + p.phase) * 18.0f * d * sway_amount;
            if (d < kCrystalFrom)
            {
                // Far: a speck, fainter the further.
                list.circle(x, p.y, 0.9f + 1.9f * d, Color::rgb(0xeef4ff, 0.25f + 0.5f * d));
                break;
            }
            if (d >= kBlurFrom)
            {
                // Out of focus: a wide soft disc with a brighter middle.
                const float t = (d - kBlurFrom) / (1.0f - kBlurFrom);
                const float soft = 9.0f + 10.0f * t;
                list.shadow({x - soft, p.y - soft, soft * 2.0f, soft * 2.0f}, soft, soft * 0.9f,
                            Color::rgb(0xffffff, 0.16f + 0.08f * t));
                list.circle(x, p.y, soft * 0.35f, Color::rgb(0xffffff, 0.10f));
                break;
            }
            // In focus: a six-armed crystal that turns as it falls, catching
            // the light as it turns (brighter, then dimmer).
            const float t = (d - kCrystalFrom) / (kBlurFrom - kCrystalFrom);
            const float arm = 4.2f + 6.0f * t;
            const float turn =
                p.phase + clock_ * (0.5f + 0.7f * p.phase / 6.2831853f) * sway_amount;
            const float glint = still_ ? 0.8f : 0.7f + 0.3f * std::sin(turn * 2.0f);
            const float alpha = (0.55f + 0.35f * t) * glint;
            const Color ink = Color::rgb(0xf6faff, alpha);
            list.shadow({x - arm * 1.6f, p.y - arm * 1.6f, arm * 3.2f, arm * 3.2f}, arm * 1.6f, arm,
                        Color::rgb(0xdfeaff, alpha * 0.25f));
            for (int i = 0; i < 3; ++i)
            {
                const float angle = turn + static_cast<float>(i) * 1.0471976f; // 60 degrees
                const float dx = std::cos(angle) * arm;
                const float dy = std::sin(angle) * arm;
                list.line(x - dx, p.y - dy, x + dx, p.y + dy, 1.1f + 0.6f * t, ink);
            }
            list.circle(x, p.y, 0.9f + 0.6f * t, ink);
            break;
        }
        case Kind::rain:
        {
            const float length = 26.0f + 46.0f * d;
            const float alpha = 0.14f + 0.3f * d;
            list.line(p.x, p.y, p.x - length * kRainSlant, p.y - length, 1.0f + 1.4f * d,
                      Color::rgb(0xcfe0f4, alpha));
            break;
        }
        case Kind::fireflies:
        {
            const float pulse =
                still_ ? 0.7f : 0.5f + 0.5f * std::sin(clock_ * (1.1f + 0.9f * d) + p.phase * 3.0f);
            const float glow = 0.25f + 0.75f * pulse * pulse;
            const float halo = 14.0f + 16.0f * d;
            list.shadow({p.x - halo, p.y - halo, halo * 2.0f, halo * 2.0f}, halo, halo,
                        Color::rgb(0xd9f26a, 0.32f * glow));
            list.circle(p.x, p.y, 1.8f + 1.6f * d, Color::rgb(0xfff4b0, 0.4f + 0.6f * glow));
            break;
        }
        case Kind::clouds:
        {
            const float width = 260.0f + 275.0f * d;
            list.shadow({p.x - width / 2, p.y, width, 64 + 60 * d}, 33, 54,
                        Color::rgb(0xb7d5ff, 0.10f + d * 0.08f));
            break;
        }
        case Kind::fire:
            list.circle(p.x, p.y, 1.1f + 3.1f * d, Color::rgb(0xff6b26, 0.20f + 0.52f * d));
            break;
        case Kind::sandstorm:
            list.line(p.x, p.y, p.x - 13.0f - 36.0f * d, p.y + 3.0f,
                      1.0f + 2.5f * d, Color::rgb(0xf7c289, 0.12f + 0.34f * d));
            break;
        case Kind::matrix:
            for (int step = 0; step < 7; ++step)
            {
                const float shade = (7 - step) / 7.0f;
                const float y = p.y - step * 12.0f;
                const gfx::Rect bit{p.x, y, 2.0f + 4.0f * d, 8.0f};
                if ((step + static_cast<int>(p.phase * 4)) % 3 == 0)
                    list.bordered_rect(bit, 0, Color::rgb(0x071b10, 0.1f), 1,
                                       Color::rgb(0x57fa9a, shade * 0.62f));
                else
                    list.rounded_rect(bit, 0, Color::rgb(0x35e880, shade * 0.54f));
            }
            break;
        case Kind::police:
        case Kind::fireworks:
        case Kind::rainbow:
        case Kind::lightning:
        case Kind::none:
            break;
        }
    }
}

} // namespace hui::orion
