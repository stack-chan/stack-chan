// Test images only. Isolate the display task from the installed MOD's current screen.
auto testMenu = std::make_unique<expression::DrawerModel>();
auto& drawer = *testMenu;
drawer.enableAvatar3d();
auto testExpression = std::make_unique<ExpressionState>();
auto& scene = *testExpression;
