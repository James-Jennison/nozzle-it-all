#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>

#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/Utils/MeshRepairSummary.hpp"

using namespace Slic3r;

namespace {
const MeshRepairRow& row(const MeshRepairSummary& s, const std::string& what)
{
    for (const MeshRepairRow& r : s.rows)
        if (r.what == what)
            return r;
    FAIL("no row " << what);
    return s.rows.front();
}
} // namespace

TEST_CASE("A repair's figures name what changed and what did not", "[MeshRepairSummary]")
{
    TriangleMeshStats before;
    before.number_of_facets = 1200;
    before.number_of_parts  = 3;
    before.open_edges       = 14;
    before.volume           = 812.5f;
    before.size             = stl_vertex(20.f, 30.f, 10.f);
    TriangleMeshStats after = before;
    after.number_of_facets  = 1188;
    after.number_of_parts   = 1;
    after.open_edges        = 0;

    const MeshRepairSummary s = summarize_mesh_repair("bracket", before, after);
    CHECK(s.name == "bracket");
    CHECK(s.changed);
    CHECK(s.rows.size() == 5);
    CHECK(row(s, "Triangles").before == "1200");
    CHECK(row(s, "Triangles").after == "1188");
    CHECK(row(s, "Triangles").changed);
    CHECK(row(s, "Separate shells").changed);
    CHECK(row(s, "Open edges").before == "14");
    CHECK(row(s, "Open edges").after == "0");
    CHECK(row(s, "Volume").before == "812.50 mm\u00b3");
    CHECK_FALSE(row(s, "Volume").changed);
    CHECK(row(s, "Size").before == "20.00 x 30.00 x 10.00 mm");
    CHECK_FALSE(row(s, "Size").changed);
}

TEST_CASE("A repair that changes no figure says so, and an unknown volume is a dash", "[MeshRepairSummary]")
{
    TriangleMeshStats stats;
    stats.number_of_facets = 12;
    stats.number_of_parts  = 1;
    stats.volume           = -1.f;
    const MeshRepairSummary s = summarize_mesh_repair("cube", stats, stats);
    CHECK_FALSE(s.changed);
    CHECK(row(s, "Volume").before == "-");
    // A volume that becomes known through the repair is a change.
    TriangleMeshStats known = stats;
    known.volume            = 8000.f;
    CHECK(row(summarize_mesh_repair("cube", stats, known), "Volume").changed);
}

TEST_CASE("The size of a mesh as an STL file is 84 bytes and 50 for each triangle", "[MeshRepairSummary]")
{
    CHECK_THAT(binary_stl_megabytes(0), Catch::Matchers::WithinAbs(0.000084, 1e-12));
    CHECK_THAT(binary_stl_megabytes(12), Catch::Matchers::WithinAbs(0.000684, 1e-12));
    CHECK_THAT(binary_stl_megabytes(1000000), Catch::Matchers::WithinAbs(50.000084, 1e-9));
}

TEST_CASE("The size said for a mesh is the size of the binary STL the app writes", "[MeshRepairSummary]")
{
    // The figure the simplify tool shows is held against a file written by the app's own STL writer.
    for (const TriangleMesh& mesh : {make_cube(20., 20., 20.), make_sphere(10., PI / 18.)}) {
        const boost::filesystem::path path = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("nia-stl-size-%%%%-%%%%.stl");
        REQUIRE(mesh.write_binary(path.string().c_str()));
        const double megabytes = double(boost::filesystem::file_size(path)) / 1e6;
        boost::filesystem::remove(path);
        CHECK_THAT(binary_stl_megabytes(mesh.facets_count()), Catch::Matchers::WithinAbs(megabytes, 1e-9));
    }
}
