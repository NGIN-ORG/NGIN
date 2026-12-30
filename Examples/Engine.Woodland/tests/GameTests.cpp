#include "../src/Workshop.hpp"

#include <iostream>
#include <stdexcept>

namespace
{
    using namespace Moss;
    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Movement(const Level& level)
    {
        Game game(level);
        for (int i = 0; i < 144; ++i) game.Step({1});
        Check(!game.Hero().grounded && game.Hero().grace, "Expected ledge grace at first ravine");
        Check(game.Step({1, true}) == Cue::Jump, "Late jump ignored");
        game.Step({});
        Check(game.Hero().vy > -400 && game.Hero().vy < 0, "Jump cut");
        for (int i = 0; i < 150; ++i) game.Step({});
        Check(game.Hero().deaths == 1 && game.Hero().foot == level.Find('P'), "Fall recovery");

        auto wall = level;
        wall.Set(6, 12, '#');
        wall.Set(4, 9, '#');
        Game test(wall);
        test.Step({0, true});
        for (int i = 0; i < 50; ++i)
        {
            test.Step({0, true});
            Check(test.Hero().foot.y >= 10 * Tile + 19, "Ceiling tunneling");
        }
        for (int i = 0; i < 80; ++i) test.Step({1});
        Check(test.Hero().foot.x == 6 * Tile - 6, "Wall collision");

        auto branch = level;
        branch.Set(4, 9, '=');
        Game jump(branch);
        for (int i = 0; i < 80; ++i) jump.Step({0, true});
        Check(jump.Hero().grounded && jump.Hero().foot.y == 9 * Tile, "Can reach four-tile branches");

        Level ledge;
        ledge.Set(10, 4, 'P');
        ledge.Set(12, 8, '~');
        ledge.Set(16, 8, 'H');
        Game moving(ledge);
        for (int i = 0; i < 90; ++i) moving.Step({});
        Check(moving.Hero().foot.y == 8 * Tile && moving.Hero().foot.x > ledge.Find('P').x, "Ride moving ledge");
    }

    void Editing(const Level& level)
    {
        Check(Level::LoadScene(IO::Path("glen.scene.json")) == level, "Scene changed authored cells");
        World::Snapshot tiles;
        const auto place = [&](UInt64 mesh, double x, double y) {
            World::Instance instance{tiles.objects.Size() + 1, {mesh}};
            instance.current.SetTranslation(Math::Vector3D{x, y, 0});
            tiles.objects.PushBack(instance);
        };
        place(7509, 4, 5);
        place(7510, 100, 5);
        place(7507, 9.3, 5.2);
        const auto sample = Level::FromTiles(tiles, true);
        Check(sample.Get(4, 12) == 'P' && sample.Get(9, 12) == '*', "Wrong tile origin or rounding");
        tiles.objects[2].current.SetTranslation(Math::Vector3D{11, 6, 0});
        Check(Level::FromTiles(tiles, true).Get(11, 11) == '*', "Tile translation ignored");
        const auto reject = [&] {
            (void)Level::FromTiles(tiles, false);
            try { (void)Level::FromTiles(tiles, true); }
            catch (const std::runtime_error&) { return; }
            throw std::runtime_error("Invalid tile scene allowed into play");
        };
        tiles.objects[2].current.SetTranslation(Math::Vector3D{4, 5, 0});
        reject();
        tiles.objects[2].current.SetTranslation(Math::Vector3D{115, 5, 0});
        reject();
        tiles.objects[2].current.SetTranslation(Math::Vector3D{16, 5, 0});
        tiles.objects[2].mesh = {7401};
        reject();
        tiles.objects[2].mesh = {7509};
        reject();

        Workshop edit(level);
        edit.Paint({14, 3}, '=');
        edit.Paint({18, 3}, '=');
        edit.Commit();
        Check(edit.Map().Get(16, 3) == '=' && edit.Map().Get(17, 3) == '=', "Stroke across chunk seam");
        edit.History(false);
        Check(edit.Map() == level, "Undo a whole stroke");
        edit.History(true);
        Check(edit.Map().Get(14, 3) == '=', "Redo stroke");
        const IO::Path path("saved.map");
        edit.Map().Save(path);
        Check(Level::Load(path) == edit.Map(), "Reload saved level");
        edit.History(false);
        edit.Paint({4, 0}, 'P');
        edit.Commit();
        edit.History(true);
        bool rejected = false;
        try { edit.Map().Save(path); }
        catch (const std::runtime_error&) { rejected = true; }
        Check(rejected && Level::Load(path).Get(16, 3) == '=', "Bad edit overwrote a valid level");
        Camera camera;
        camera.Follow(128, 16, true);
        Check(camera.Pick(640, 360, 1280, 720) == Point{20, 7}, "Zoomed pointer");
        Check(camera.Pick(1, 1, 960, 720) == Point{-1, -1}, "Letterbox must not edit a tile");
    }

    void Test()
    {
        const auto level = Level::Load(IO::Path("glen.map"));
        Check(Level::Parse(level.Serialize().View()) == level, "Level round trip");
        Game game(level);
        const auto run = ReadReplay(IO::Path("trail.run"));
        Containers::Vector<Runner> positions;
        std::array<unsigned, 8> triggers{};
        for (const auto action : run)
        {
            ++triggers[unsigned(game.Step(action))];
            positions.PushBack(game.Hero());
        }
        Check(game.Hero().won && game.Count() == 10 && !game.Hero().deaths, "Replay did not reach the shrine");
        Check(triggers[unsigned(Cue::Home)] == 1 && triggers[unsigned(Cue::Ember)] == 10 &&
              triggers[unsigned(Cue::Jump)] == 7, "Replay cues");
        game.Step({.restart = true});
        Check(game.Count() == 0 && game.Time() == 0 && !game.Hero().won, "Restart did not reset the level");
        for (UIntSize i = 0; i < run.Size(); ++i)
        {
            game.Step(run[i]);
            Check(game.Hero() == positions[i], "Replay changed after restart");
        }
        Movement(level);
        Editing(level);
        std::cout << "Mosslight: " << run.Size() << " exact ticks, 10 embers, 7 jumps, 0 deaths\n";
    }
}

int main()
try
{
    Test();
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
