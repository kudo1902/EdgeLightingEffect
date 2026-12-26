// Runs the two host translation units. Nothing here makes a GL call: the gate
// is that they COMPILE together in either order and LINK against the library.
namespace HostGlFirst
{
    int Run();
}
namespace HostGlLast
{
    int Run();
}

int main()
{
    return HostGlFirst::Run() + HostGlLast::Run();
}
