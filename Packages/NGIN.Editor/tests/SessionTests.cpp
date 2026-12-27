#include <NGIN/Editor/Session.hpp>

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/FileView.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace
{
    using namespace NGIN;
    constexpr std::string_view Source = R"({
        "version":1,"name":"Grove","extras":{"grid":true},"objects":[
            {"id":18446744073709551615,"parent":3,"mesh":102,"name":"Fir",
             "local":[1,0,0,3, 0,1,0,0, 0,0,1,0],"tag":[1,2]},
            {"id":3,"parent":1,"local":[1,0,0,2, 0,1,0,0, 0,0,1,0]},
            {"id":1,"local":[2,0,0,5, 0,1,0,0, 0,0,1,0]},
            {"id":4,"parent":1}
        ]
    })";

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Require(const Editor::Session::Result& result)
    {
        if (!result) throw std::runtime_error(result.error().CStr());
    }

    struct Scratch
    {
        IO::LocalFileSystem files;
        IO::Path directory;

        Scratch()
        {
            auto path = files.CreateTempDirectory({}, "ngin-editor-");
            Check(path.has_value(), "Create test folder");
            directory = *path;
        }

        ~Scratch() { (void)files.RemoveDirectory(directory, {.recursive = true}); }

        auto Write(std::string_view name, std::string_view text) -> IO::Path
        {
            auto path = directory.Join(name);
            Check(IO::WriteAllText(files, path, text).has_value(), "Write fixture");
            return path;
        }

        auto Read(const IO::Path& path) -> std::string
        {
            const auto text = IO::ReadAllText(files, path);
            Check(text.has_value(), "Read saved file");
            return std::string(text->View());
        }
    };

    void Transactions(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        Check(session.Path().IsEmpty() && !session.Save() && !session.BeginEdit(), "Empty session");
        const auto scene = scratch.Write("source.json", Source);
        Require(session.Open(scene, pack));
        Check(!session.Dirty() && !session.Selected() && session.Path().IsAbsolute(), "Initial state");
        Check(!session.Find(0) && !session.WorldTransform(0) && !session.Select(98), "Invalid ID");
        Check(session.Document().Name() == "Grove" && session.Find(UINT64_MAX)->Name() == "Fir", "Names");
        Require(session.Select(1));
        Check(!session.Select(98) && session.Selected() == 1, "Selection lost on error");
        Check(session.WorldTransform(UINT64_MAX)->Translation().X() == 15, "Initial world pose");
        const auto initial = session.Find(1)->local;
        auto moved = initial;
        Require(session.BeginEdit());
        Check(!session.Dirty() && session.Editing() && !session.BeginEdit(), "Nested edit");
        for (int i = 1; i <= 50; ++i)
        {
            moved(0, 3) = 5 + i;
            Require(session.Preview(moved));
            Check(session.WorldTransform(UINT64_MAX)->Translation().X() == 15 + i, "Stale child preview");
        }
        Check(session.Dirty() && !session.Select(0) && !session.CanUndo() && !session.CanRedo() &&
              !session.SetLocal(initial) && !session.Undo() && !session.Redo() && !session.Save() &&
              !session.Open(scene, pack, true), "Edit allowed a conflicting command");
        auto invalid = moved;
        invalid(0, 0) = std::numeric_limits<F64>::max();
        Check(!session.Preview(invalid) && session.Find(1)->local == moved &&
              session.WorldTransform(UINT64_MAX)->Translation().X() == 65 &&
              session.WorldTransform(4)->Translation().X() == 55, "Overflow left stale poses");
        Require(session.Commit());
        Check(!session.Editing() && session.CanUndo() && !session.CanRedo(), "Commit");
        Require(session.Select(UINT64_MAX));
        Require(session.Undo());
        Check(session.Selected() == UINT64_MAX && !session.Dirty() && !session.CanUndo() &&
              session.Find(1)->local == initial, "Drag was not a single undo");
        Require(session.Select(1));
        Require(session.BeginEdit());
        Require(session.Preview(moved));
        Require(session.Cancel());
        Check(!session.Dirty() && session.Find(1)->local == initial && session.CanRedo(), "Cancel discarded redo");
        Require(session.SetLocal(initial));
        Check(session.CanRedo() && !session.Dirty(), "No-op command discarded redo");
        Require(session.Redo());
        Check(session.Find(1)->local == moved && session.Dirty(), "Redo");
        invalid(0, 0) = std::numeric_limits<F64>::quiet_NaN();
        Check(!session.SetLocal(invalid) && !session.Editing() && session.Find(1)->local == moved,
              "Non-finite local accepted");
        Check(!session.Cancel() && !session.Commit() && !session.Preview(initial), "Missing transaction");
        Require(session.Select(0));
        Check(!session.SetLocal(initial) && scratch.Read(scene) == Source, "Edits modified source on disk");
    }

    void Savepoints(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("save.json", Source);
        Require(session.Open(path, pack));
        Require(session.Select(UINT64_MAX));
        auto local = session.Find(UINT64_MAX)->local;
        local(1, 2) = 0.125;
        local(0, 3) = 1e10 + 0.125;
        Require(session.SetLocal(local));
        Require(session.Save());
        const auto saved = scratch.Read(path);
        Check(!session.Dirty() && session.CanUndo() && saved.contains(R"("tag":[1,2])") &&
              saved.contains(R"("extras":{"grid":true})"), "Save lost history or metadata");
        Require(session.Undo());
        Check(session.Dirty(), "Undo past savepoint");
        Require(session.Redo());
        Check(!session.Dirty(), "Redo to savepoint");
        Require(session.Undo());
        Require(session.Select(3));
        Require(session.SetLocal(Math::AffineMatrix3D{}));
        Check(session.Dirty() && !session.CanRedo() && !session.Redo(), "New branch reused old savepoint");
        Check(!session.Open(path, pack) && session.Dirty(), "Reopened over unsaved work");
        const auto copy = scratch.directory.Join("copy.json");
        Require(session.SaveAs(copy));
        Check(!session.Dirty() && session.Path().View() == copy.View() && scratch.Read(path) == saved,
              "Save As overwrote original");
        Require(session.Undo());
        Check(session.Dirty(), "Save As cleared history");
        Require(session.Open(path, pack, true));
        Check(!session.Dirty() && !session.CanUndo() && !session.CanRedo() && session.Selected() == 0 &&
              session.Find(UINT64_MAX)->local == local && session.Find(UINT64_MAX)->mesh.value == 102,
              "Reopen did not restore saved scene");
    }

    void Failures(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("active.json", Source);
        Require(session.Open(path, pack));
        Require(session.Select(1));
        Require(session.SetLocal(Math::AffineMatrix3D{}));
        const auto existing = scratch.Write("another.json", "do not replace");
        Check(!session.Open(existing, pack, true), "Accepted malformed scene");
        const auto missingAsset = scratch.Write("bad.json", R"({"version":1,"objects":[{"id":1,"mesh":101}]})");
        Check(!session.Open(missingAsset, pack, true), "Missing pack asset accepted");
        Check(!session.SaveAs(existing) && scratch.Read(existing) == "do not replace", "Clobbered another file");
        Check(!session.SaveAs(scratch.directory.Join("absent/file.json")) && scratch.Read(path) == Source,
              "Failed save changed source");
        std::string external(Source);
        external.replace(external.find("Grove"), 5, "Glade");
        scratch.Write("active.json", external);
        Check(!session.Save() && !session.SaveAs(path) && scratch.Read(path) == external,
              "Overwrote same-size external edit");
        Check(scratch.files.RemoveFile(path).has_value() && !session.Save(), "Recreated removed file");
        Check(session.Path().View() == path.View() && session.Dirty() && session.Selected() == 1 &&
              session.CanUndo() && session.Find(1)->local == Math::AffineMatrix3D{}, "Failure damaged session");
        Require(session.SaveAs(scratch.directory.Join("recovered.json")));
        Require(session.Undo());
        Require(session.Save());
        Check(!session.Dirty(), "Recovery failed");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 2, "Expected cooked pack");
    IO::FileView file;
    Check(file.Open(IO::Path(argv[1])).has_value(), "Cannot map cooked pack");
    auto pack = Assets::PackView::Open(file.Data());
    Check(pack.has_value(), "Invalid cooked pack");
    Scratch scratch;
    Transactions(scratch, *pack);
    Savepoints(scratch, *pack);
    Failures(scratch, *pack);
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
