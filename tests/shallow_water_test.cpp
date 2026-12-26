// SPDX-License-Identifier: GPL-3.0-only
#include "shallow_water.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <functional>

using namespace neweden;
using Catch::Approx;

namespace {

ShallowWater waterOver(std::uint32_t columns, std::uint32_t rows,
                       const std::function<float(int, int)> &ground)
{
    std::vector<float> heights;
    for (std::uint32_t row = 0; row < rows; ++row) {
        for (std::uint32_t column = 0; column < columns; ++column)
            heights.push_back(ground(int(column), int(row)));
    }
    return ShallowWater(columns, rows, 1, std::move(heights));
}

void fillTo(ShallowWater &water, float level)
{
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < water.columns(); ++column)
            water.fill(column, row, level);
    }
}

// What holds for any water, whatever it does: no cell has less than no water, none runs faster
// than the fastest, and every value is a number.
void checkSound(ShallowWater &water)
{
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < water.columns(); ++column) {
            const ShallowWater::Cell &cell = water.cell(column, row);
            REQUIRE(std::isfinite(cell.depth));
            REQUIRE(std::isfinite(cell.speed[0]));
            REQUIRE(std::isfinite(cell.speed[1]));
            REQUIRE(std::isfinite(cell.foam));
            CHECK(cell.depth >= 0);
            CHECK(cell.foam >= 0);
            CHECK(std::hypot(cell.speed[0], cell.speed[1]) <= water.settings().fastest * 1.001f);
        }
    }
}

// A bed with bumps, between 0 and 2 high.
float bumpyBed(int column, int row)
{
    return 1 + 0.6f * std::sin(float(column) * 0.7f) + 0.4f * std::cos(float(row) * 0.9f);
}

} // namespace

TEST_CASE("A lake at rest stays at rest, whatever its bed is like")
{
    ShallowWater water = waterOver(24, 24, bumpyBed);
    fillTo(water, 3);
    water.run(5);
    checkSound(water);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < water.columns(); ++column) {
            CHECK(water.levelAt(column, row) == Approx(3).margin(1e-3));
            CHECK(std::hypot(water.cell(column, row).speed[0], water.cell(column, row).speed[1])
                  < 1e-3f);
            CHECK(water.cell(column, row).foam < 1e-3f);
        }
    }
}

TEST_CASE("An island in a lake at rest stays dry, and the lake around it at rest")
{
    // A hill in the middle that rises to 5, in a lake at 3.
    ShallowWater water = waterOver(24, 24, [](int column, int row) {
        const float away = std::hypot(float(column) - 11.5f, float(row) - 11.5f);
        return bumpyBed(column, row) + std::max(4 - away, 0.0f);
    });
    fillTo(water, 3);
    const double before = water.volume();
    water.run(5);
    checkSound(water);
    CHECK(water.volume() == Approx(before).epsilon(1e-3));
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < water.columns(); ++column) {
            if (water.groundAt(column, row) > 3.05f)
                CHECK(ShallowWater::isDry(water.cell(column, row).depth));
            else if (water.groundAt(column, row) < 2.9f)
                CHECK(water.levelAt(column, row) == Approx(3).margin(0.02));
        }
    }
}

TEST_CASE("Water that runs is neither made nor lost")
{
    // A dam breaks in a closed box: deep water on one side, shallow on the other.
    ShallowWater water = waterOver(40, 12, [](int, int) { return 0.0f; });
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < water.columns(); ++column)
            water.fill(column, row, column < 20 ? 2.0f : 0.5f);
    }
    const double before = water.volume();
    for (int i = 0; i < 20; ++i) {
        water.run(0.25f);
        checkSound(water);
        CHECK(water.volume() == Approx(before).epsilon(1e-3));
    }
    // It has run over to the shallow side: the far end is deeper than it was.
    CHECK(water.cell(38, 6).depth > 0.6f);
    CHECK(water.cell(1, 6).depth < 1.9f);
}

TEST_CASE("Water runs downhill from a lake that is held at its level, and the lake stays full")
{
    // A slope that falls along the columns, with a lake held at its top and a way out at its foot.
    const auto bed = [](int column, int) { return 10 - 0.2f * float(column); };
    ShallowWater water = waterOver(40, 8, bed);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        water.hold(0, row, bed(0, 0) + 1);
        water.hold(39, row, bed(39, 0));
    }
    water.run(30);
    checkSound(water);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        CHECK(water.cell(0, row).depth == Approx(1));
        CHECK(water.cell(39, row).depth == Approx(0).margin(1e-6));
        for (std::uint32_t column = 2; column < 38; ++column) {
            CHECK_FALSE(ShallowWater::isDry(water.cell(column, row).depth));
            CHECK(water.cell(column, row).speed[0] > 0.1f);
        }
    }
}

TEST_CASE("Water leaves a held lake without a step in its surface")
{
    // A deep lake, held in the first four columns, that runs out over a sill at column 30.
    const auto bed = [](int column, int) { return column < 30 ? 0.0f : 7.0f; };
    ShallowWater water = waterOver(40, 6, bed);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < 4; ++column)
            water.hold(column, row, 10);
        for (std::uint32_t column = 4; column < 30; ++column)
            water.fill(column, row, 10);
        water.hold(39, row, 0);
    }
    water.run(120);
    checkSound(water);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        const float speed = water.cell(4, row).speed[0];
        CHECK(speed > 0.3f);
        // Still water that starts to run comes down by this much, and no more.
        CHECK(10 - water.levelAt(4, row) < speed * speed / (2 * 9.81f) + 0.02f);
        CHECK(water.levelAt(3, row) == Approx(10));
    }
}

TEST_CASE("Water leaves into an outlet at the set speed, and stays deep up to it")
{
    // A level channel from a held lake, once along the columns and once along the rows, and to
    // either end.
    const float depth = 5;
    const std::uint32_t length = 60, width = 4;
    for (const bool isAlongRows : {false, true}) {
        for (const bool isBackwards : {false, true}) {
            CAPTURE(isAlongRows, isBackwards);
            ShallowWater water = waterOver(isAlongRows ? width : length, isAlongRows ? length : width,
                                           [](int, int) { return 0.0f; });
            const auto at = [&](std::uint32_t along, std::uint32_t across) {
                const std::uint32_t place = isBackwards ? length - 1 - along : along;
                return isAlongRows ? std::array{across, place} : std::array{place, across};
            };
            fillTo(water, depth);
            for (std::uint32_t across = 0; across < width; ++across) {
                for (std::uint32_t along = 0; along < 4; ++along)
                    water.hold(at(along, across)[0], at(along, across)[1], depth);
                const auto end = at(length - 1, across);
                water.hold(end[0], end[1], ShallowWater::Outlet);
            }
            water.run(480); // until the waves from its start have died down
            checkSound(water);
            const float leaves = water.settings().leaves;
            for (std::uint32_t across = 0; across < width; ++across) {
                const auto end = at(length - 1, across);
                CHECK(water.cell(end[0], end[1]).depth == 0);
                for (std::uint32_t along = 4; along < length - 1; ++along) {
                    const auto place = at(along, across);
                    const ShallowWater::Cell &cell = water.cell(place[0], place[1]);
                    CHECK(cell.depth > 0.9f * depth);
                    CHECK(cell.speed[isAlongRows ? 1 : 0] * (isBackwards ? -1.0f : 1.0f)
                          == Approx(leaves).epsilon(0.1));
                }
            }
        }
    }
}

TEST_CASE("An outlet takes no more water than the set speed carries, however shallow it is")
{
    for (const float depth : {3.0f, 0.5f, 0.05f}) {
        CAPTURE(depth);
        ShallowWater water = waterOver(30, 4, [](int, int) { return 0.0f; });
        fillTo(water, depth);
        for (std::uint32_t row = 0; row < water.rows(); ++row)
            water.hold(29, row, ShallowWater::Outlet);
        double before = water.volume();
        const double most = double(water.settings().leaves) * double(depth) * water.rows();
        for (int second = 0; second < 20; ++second) {
            water.run(1);
            checkSound(water);
            const double now = water.volume();
            CHECK(now < before);
            CHECK(before - now < most * 1.05);
            before = now;
        }
    }
}

TEST_CASE("A hill under the water of a river doesn't reduce its flow")
{
    // A channel that is refilled all along, with a hill on its bed in the middle that takes up two
    // thirds of its depth, and a way out at its end.
    const auto bed = [](int column, int) {
        const float away = float(column) - 30;
        return 3 - 0.02f * float(column) + 2 * std::exp(-away * away / 20);
    };
    ShallowWater water = waterOver(60, 6, bed);
    const auto plane = [](int column) { return 6 - 0.02f * float(column); };
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < 59; ++column) {
            water.fill(column, row, plane(int(column)));
            water.refill(column, row, plane(int(column)), true);
        }
        water.hold(59, row, bed(59, 0));
    }
    water.run(120);
    checkSound(water);
    const auto flowAt = [&water](std::uint32_t column) {
        return double(water.cell(column, 3).depth) * water.cell(column, 3).speed[0];
    };
    // As much as comes to the foot of the hill runs over it and on, and what refilling adds.
    const std::uint32_t foot = 22;
    CHECK(flowAt(foot) > 1);
    for (std::uint32_t column = foot + 1; column < 59; ++column)
        CHECK(flowAt(column) > flowAt(foot));
}

TEST_CASE("A steep stretch of a river doesn't flood the flat one below it")
{
    // A channel that is refilled all along: steep at first, then all but level, and a way out.
    const auto bed = [](int column, int) {
        return column < 20 ? 14.0f - 0.5f * float(column) : 4.0f - 0.002f * float(column - 20);
    };
    const auto plane = [bed](int column) { return bed(column, 0) + 2; };
    ShallowWater water = waterOver(100, 6, bed);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < 99; ++column) {
            water.fill(column, row, plane(int(column)));
            water.refill(column, row, plane(int(column)), true);
        }
        water.hold(99, row, ShallowWater::Outlet);
    }
    const float most = water.settings().backsUp;
    const auto highest = [&](ShallowWater solver) {
        solver.run(90);
        checkSound(solver);
        float rise = -100;
        for (std::uint32_t row = 0; row < solver.rows(); ++row) {
            for (std::uint32_t column = 26; column < 99; ++column) // past where it breaks
                rise = std::max(rise, solver.levelAt(column, row) - plane(int(column)));
        }
        return rise;
    };
    CHECK(highest(water) < most + 0.2f);
    water.settings().backsUp = 1000;
    CHECK(highest(water) > most + 0.5f); // or there is nothing to keep from flooding
}

TEST_CASE("A deep lake that a river leaves stays smooth")
{
    // Refilled all over, with a channel out of the middle of one side to a way out.
    const auto bed = [](int column, int row) {
        return column < 40 ? 0.0f : row >= 16 && row <= 23 ? 18.0f : 30.0f;
    };
    ShallowWater water = waterOver(50, 40, bed);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < 49; ++column) {
            water.fill(column, row, 22);
            if (bed(int(column), int(row)) < 22)
                water.refill(column, row, 22);
        }
        water.hold(49, row, bed(49, int(row)));
    }
    water.run(60);
    checkSound(water);
    CHECK(water.cell(38, 20).speed[0] > 0.2f); // it runs out
    for (std::uint32_t row = 2; row < 38; ++row) {
        for (std::uint32_t column = 2; column < 30; ++column) {
            const float around = (water.levelAt(column - 2, row) + water.levelAt(column + 2, row)
                                  + water.levelAt(column, row - 2) + water.levelAt(column, row + 2))
                    / 4;
            CHECK(water.levelAt(column, row) == Approx(around).margin(0.01));
        }
    }
}

TEST_CASE("What falls into the water adds as much to it, and runs away to all sides")
{
    ShallowWater water = waterOver(21, 21, [](int, int) { return 0.0f; });
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < water.columns(); ++column)
            water.fill(column, row, 2);
    }
    const double before = water.volume();
    for (std::uint32_t row = 9; row <= 11; ++row) {
        for (std::uint32_t column = 9; column <= 11; ++column)
            water.pour(column, row, 0.5f);
    }
    water.run(2);
    checkSound(water);
    const double poured = 9 * 0.5 * 2 * double(water.cellSize()) * double(water.cellSize());
    CHECK(water.volume() - before == Approx(poured).epsilon(0.01));
    CHECK(water.cell(14, 10).speed[0] > 0);
    CHECK(water.cell(6, 10).speed[0] < 0);
    CHECK(water.cell(10, 14).speed[1] > 0);
    CHECK(water.cell(10, 6).speed[1] < 0);
}

TEST_CASE("Water goes around what stands in its way, and comes together again behind it")
{
    // The same slope with a rock in the middle of it, from row 5 to 10 of 16.
    const auto bed = [](int column, int row) {
        const bool isRock = column >= 14 && column <= 19 && row >= 5 && row <= 10;
        return 10 - 0.2f * float(column) + (isRock ? 6.0f : 0.0f);
    };
    ShallowWater water = waterOver(40, 16, bed);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        water.hold(0, row, bed(0, 0) + 1);
        water.hold(39, row, bed(39, 0));
    }
    water.run(40);
    checkSound(water);
    // The rock stays dry; the water runs past it on both sides...
    CHECK(ShallowWater::isDry(water.cell(16, 7).depth));
    CHECK(water.cell(16, 2).speed[0] > 0.1f);
    CHECK(water.cell(16, 13).speed[0] > 0.1f);
    // ...and behind it the two meet: there is water again in the rock's lee, running on.
    for (std::uint32_t row = 5; row <= 10; ++row) {
        CHECK_FALSE(ShallowWater::isDry(water.cell(30, row).depth));
        CHECK(water.cell(30, row).speed[0] > 0.1f);
    }
}

TEST_CASE("Foam comes where running water is thrown about, not where it runs evenly")
{
    // A slope with a step down in it at column 20.
    const auto bed = [](int column, int) {
        return 10 - 0.05f * float(column) - (column >= 20 ? 2.0f : 0.0f);
    };
    ShallowWater water = waterOver(40, 8, bed);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        water.hold(0, row, bed(0, 0) + 1);
        water.hold(39, row, bed(39, 0));
    }
    water.run(30);
    checkSound(water);
    float atStep = 0, upstream = 0;
    for (std::uint32_t column = 19; column <= 24; ++column)
        atStep = std::max(atStep, water.cell(column, 4).foam);
    for (std::uint32_t column = 5; column <= 12; ++column)
        upstream = std::max(upstream, water.cell(column, 4).foam);
    CHECK(atStep > 0.05f);
    CHECK(atStep > 2 * upstream);
}

TEST_CASE("Water foams where a fall lands in it, and the current takes that along")
{
    // A river that runs evenly, with and without water that falls into it at columns 10 to 14.
    const auto bed = [](int column, int) { return 10 - 0.02f * float(column); };
    const auto foamAlong = [&bed](float poured) {
        ShallowWater water = waterOver(60, 8, bed);
        for (std::uint32_t row = 0; row < water.rows(); ++row) {
            water.hold(0, row, bed(0, 0) + 1);
            water.hold(59, row, bed(59, 0));
            for (std::uint32_t column = 10; column <= 14; ++column)
                water.pour(column, row, poured);
        }
        water.run(60);
        checkSound(water);
        std::vector<float> foam;
        for (std::uint32_t column = 0; column < water.columns(); ++column)
            foam.push_back(water.cell(column, 4).foam);
        return foam;
    };
    const std::vector<float> without = foamAlong(0), with = foamAlong(0.2f);
    CHECK(with[14] > 10 * without[14]);
    CHECK(with[25] > 2 * without[25]); // well past where it lands
    CHECK(with[25] < with[14]); // but it fades on the way
    CHECK(with[50] < with[25]);
}

TEST_CASE("A slow river foams at an island and at a hill that all but reaches its surface")
{
    // A wide, slow river 3 metres deep, with a hill in the middle that rises by so many metres.
    const auto foamWith = [](float height) {
        ShallowWater water = waterOver(80, 30, [height](int column, int row) {
            const float away = std::hypot(float(column) - 30, float(row) - 14.5f);
            return std::max(height - 0.5f * away, 0.0f);
        });
        fillTo(water, 3);
        for (std::uint32_t row = 0; row < water.rows(); ++row) {
            for (std::uint32_t column = 0; column < 4; ++column)
                water.hold(column, row, 3);
            water.hold(79, row, ShallowWater::Outlet);
        }
        water.run(120);
        checkSound(water);
        CHECK(water.cell(12, 14).speed[0] < 1.5f);
        CHECK(water.cell(12, 14).foam < 0.01f); // none before it comes there
        float most = 0;
        for (std::uint32_t row = 5; row < 25; ++row) {
            for (std::uint32_t column = 20; column < 60; ++column)
                most = std::max(most, water.cell(column, row).foam);
        }
        return most;
    };
    CHECK(foamWith(0) < 0.01f); // an even bed
    CHECK(foamWith(1) < 0.08f); // deep under the water
    CHECK(foamWith(2.8f) > 0.2f);
    CHECK(foamWith(5) > 0.2f);
}

TEST_CASE("A lake that drifts over a shoal doesn't foam there, but a river does")
{
    const auto foamOf = [](bool isRiver) {
        ShallowWater water = waterOver(60, 30, [](int column, int row) {
            const float away = std::hypot(float(column) - 30, float(row) - 14.5f);
            return std::max(2.6f - 0.3f * away, 0.0f);
        });
        fillTo(water, 3);
        for (std::uint32_t row = 0; row < water.rows(); ++row) {
            for (std::uint32_t column = 0; column < water.columns(); ++column) {
                water.refill(column, row, 3, isRiver);
                water.lead(column, row, {0.45f, 0});
            }
            water.hold(59, row, 3);
        }
        water.run(60);
        checkSound(water);
        CHECK(water.cell(30, 5).speed[0] > 0.1f); // it drifts
        float most = 0;
        for (std::uint32_t row = 5; row < 25; ++row) {
            for (std::uint32_t column = 15; column < 45; ++column)
                most = std::max(most, water.cell(column, row).foam);
        }
        return most;
    };
    CHECK(foamOf(true) > 0.2f);
    CHECK(foamOf(false) < 0.05f);
}

TEST_CASE("Deep water that runs up a gentle rise in its bed doesn't foam")
{
    // A deep lake, held at one end, whose bed comes up to a river 4 metres deep.
    ShallowWater water = waterOver(80, 8, [](int column, int) {
        return std::clamp(0.3f * float(column - 10), 0.0f, 10.0f);
    });
    fillTo(water, 14);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < 4; ++column)
            water.hold(column, row, 14);
        water.hold(79, row, ShallowWater::Outlet);
    }
    water.run(120);
    checkSound(water);
    CHECK(water.cell(60, 4).speed[0] > 0.3f); // it runs
    for (std::uint32_t column = 0; column < 75; ++column)
        CHECK(water.cell(column, 4).foam < 0.01f);
}

TEST_CASE("There is as much foam however long the steps are")
{
    const auto bed = [](int column, int) {
        return 10 - 0.05f * float(column) - (column >= 20 ? 2.0f : 0.0f);
    };
    // The foam on all of the water, after the same time in steps of a length.
    const auto foamAfter = [&bed](float step) {
        ShallowWater water = waterOver(40, 8, bed);
        for (std::uint32_t row = 0; row < water.rows(); ++row) {
            water.hold(0, row, bed(0, 0) + 1);
            water.hold(39, row, bed(39, 0));
        }
        for (float left = 20; left > 0; left -= step) {
            REQUIRE(step <= water.longestStep());
            water.step(step);
        }
        float sum = 0;
        for (std::uint32_t row = 0; row < water.rows(); ++row) {
            for (std::uint32_t column = 0; column < water.columns(); ++column)
                sum += water.cell(column, row).foam;
        }
        return sum;
    };
    const float slowFrames = foamAfter(1.0f / 60);
    CHECK(slowFrames > 1);
    CHECK(foamAfter(1.0f / 300) == Approx(slowFrames).epsilon(0.1));
}

TEST_CASE("A river runs on along its course, however level its planes are")
{
    const auto speedAfter = [](bool isLed) {
        ShallowWater water = waterOver(60, 6, [](int, int) { return 0.0f; });
        fillTo(water, 2);
        for (std::uint32_t row = 0; row < water.rows(); ++row) {
            for (std::uint32_t column = 0; column < water.columns(); ++column) {
                if (column == 0 || column + 1 == water.columns())
                    water.hold(column, row, 2); // as high at both ends
                else if (isLed)
                    water.lead(column, row, {1, 0});
            }
        }
        water.run(60);
        checkSound(water);
        return water.cell(30, 3).speed[0];
    };
    CHECK(speedAfter(false) == Approx(0).margin(1e-3));
    const float led = speedAfter(true);
    CHECK(led > 0.5f * ShallowWater::Settings().runsAt);
    CHECK(led <= 1.05f * ShallowWater::Settings().runsAt);
}

TEST_CASE("A river that has a speed of its own runs at that, and leaves at it")
{
    for (const float speed : {0.3f, 0.6f, 1.8f}) {
        ShallowWater water = waterOver(60, 6, [](int, int) { return 0.0f; });
        fillTo(water, 2);
        for (std::uint32_t row = 0; row < water.rows(); ++row) {
            for (std::uint32_t column = 0; column < water.columns(); ++column) {
                if (column == 0)
                    water.hold(column, row, 2);
                else if (column + 1 == water.columns())
                    water.hold(column, row, ShallowWater::Outlet);
                if (column > 0)
                    water.lead(column, row, {1, 0}, speed);
            }
        }
        water.run(60);
        checkSound(water);
        INFO("at " << speed);
        CHECK(water.cell(30, 3).speed[0] == Approx(speed).epsilon(0.2));
        CHECK(water.cell(57, 3).speed[0] == Approx(speed).epsilon(0.2));
    }
}

TEST_CASE("Ground that is all but dry has no foam")
{
    // Films of water, each too thin to count, run down a steep bank.
    const auto bank = [](int column, int) { return 20 - 1.0f * float(column); };
    ShallowWater water = waterOver(20, 8, bank);
    for (std::uint32_t row = 0; row < water.rows(); ++row) {
        for (std::uint32_t column = 0; column < water.columns(); ++column)
            water.fill(column, row, water.groundAt(column, row) + 0.0005f);
    }
    for (int step = 0; step < 20; ++step) {
        std::vector<bool> dry;
        for (std::uint32_t column = 0; column < water.columns(); ++column)
            dry.push_back(ShallowWater::isDry(water.cell(column, 4).depth));
        water.step(0.01f);
        for (std::uint32_t column = 0; column < water.columns(); ++column) {
            if (dry[column])
                CHECK(water.cell(column, 4).foam == 0);
        }
    }
}

TEST_CASE("A step is no longer than the water can take")
{
    ShallowWater water = waterOver(16, 16, [](int, int) { return 0.0f; });
    CHECK(std::isinf(water.longestStep())); // dry: nothing moves
    fillTo(water, 1);
    const float shallow = water.longestStep();
    fillTo(water, 4);
    CHECK(water.longestStep() < shallow); // deeper water's waves are faster
    CHECK(water.longestStep() > 0);
}
