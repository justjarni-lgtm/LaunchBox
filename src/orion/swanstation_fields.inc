// SwanStationPS5 settings_screen.c and core/swanstation_options.c at 0a97ead.
// The stored values follow the upstream option tables, including non-sequential shader IDs.
constexpr std::string_view kSwanChoices1 =
    "25|26|27|28|29|30|31|32|33|34|35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56"
    "|57|58|59|60|61|62|63|64|65|66|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|8"
    "8|89|90|91|92|93|94|95|96|97|98|99|100|101|102|103|104|105|106|107|108|109|110|111|112|113|114|"
    "115|116|117|118|119|120|121|122|123|124|125|126|127|128|129|130|131|132|133|134|135|136|137|138"
    "|139|140|141|142|143|144|145|146|147|148|149|150";
constexpr std::string_view kSwanChoices2 =
    "-500|-499|-498|-497|-496|-495|-494|-493|-492|-491|-490|-489|-488|-487|-486|-485|-484|-483|-"
    "482|-481|-480|-479|-478|-477|-476|-475|-474|-473|-472|-471|-470|-469|-468|-467|-466|-465|-464|-"
    "463|-462|-461|-460|-459|-458|-457|-456|-455|-454|-453|-452|-451|-450|-449|-448|-447|-446|-445|-"
    "444|-443|-442|-441|-440|-439|-438|-437|-436|-435|-434|-433|-432|-431|-430|-429|-428|-427|-426|-"
    "425|-424|-423|-422|-421|-420|-419|-418|-417|-416|-415|-414|-413|-412|-411|-410|-409|-408|-407|-"
    "406|-405|-404|-403|-402|-401|-400|-399|-398|-397|-396|-395|-394|-393|-392|-391|-390|-389|-388|-"
    "387|-386|-385|-384|-383|-382|-381|-380|-379|-378|-377|-376|-375|-374|-373|-372|-371|-370|-369|-"
    "368|-367|-366|-365|-364|-363|-362|-361|-360|-359|-358|-357|-356|-355|-354|-353|-352|-351|-350|-"
    "349|-348|-347|-346|-345|-344|-343|-342|-341|-340|-339|-338|-337|-336|-335|-334|-333|-332|-331|-"
    "330|-329|-328|-327|-326|-325|-324|-323|-322|-321|-320|-319|-318|-317|-316|-315|-314|-313|-312|-"
    "311|-310|-309|-308|-307|-306|-305|-304|-303|-302|-301|-300|-299|-298|-297|-296|-295|-294|-293|-"
    "292|-291|-290|-289|-288|-287|-286|-285|-284|-283|-282|-281|-280|-279|-278|-277|-276|-275|-274|-"
    "273|-272|-271|-270|-269|-268|-267|-266|-265|-264|-263|-262|-261|-260|-259|-258|-257|-256|-255|-"
    "254|-253|-252|-251|-250|-249|-248|-247|-246|-245|-244|-243|-242|-241|-240|-239|-238|-237|-236|-"
    "235|-234|-233|-232|-231|-230|-229|-228|-227|-226|-225|-224|-223|-222|-221|-220|-219|-218|-217|-"
    "216|-215|-214|-213|-212|-211|-210|-209|-208|-207|-206|-205|-204|-203|-202|-201|-200|-199|-198|-"
    "197|-196|-195|-194|-193|-192|-191|-190|-189|-188|-187|-186|-185|-184|-183|-182|-181|-180|-179|-"
    "178|-177|-176|-175|-174|-173|-172|-171|-170|-169|-168|-167|-166|-165|-164|-163|-162|-161|-160|-"
    "159|-158|-157|-156|-155|-154|-153|-152|-151|-150|-149|-148|-147|-146|-145|-144|-143|-142|-141|-"
    "140|-139|-138|-137|-136|-135|-134|-133|-132|-131|-130|-129|-128|-127|-126|-125|-124|-123|-122|-"
    "121|-120|-119|-118|-117|-116|-115|-114|-113|-112|-111|-110|-109|-108|-107|-106|-105|-104|-103|-"
    "102|-101|-100|-99|-98|-97|-96|-95|-94|-93|-92|-91|-90|-89|-88|-87|-86|-85|-84|-83|-82|-81|-80|-"
    "79|-78|-77|-76|-75|-74|-73|-72|-71|-70|-69|-68|-67|-66|-65|-64|-63|-62|-61|-60|-59|-58|-57|-"
    "56|-55|-54|-53|-52|-51|-50|-49|-48|-47|-46|-45|-44|-43|-42|-41|-40|-39|-38|-37|-36|-35|-34|-"
    "33|-32|-31|-30|-29|-28|-27|-26|-25|-24|-23|-22|-21|-20|-19|-18|-17|-16|-15|-14|-13|-12|-11|-"
    "10|-9|-8|-7|-6|-5|-4|-3|-2|-"
    "1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|3"
    "4|35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56|57|58|59|60|61|62|63|64|65|"
    "66|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|88|89|90|91|92|93|94|95|96|97"
    "|98|99|100|101|102|103|104|105|106|107|108|109|110|111|112|113|114|115|116|117|118|119|120|121|"
    "122|123|124|125|126|127|128|129|130|131|132|133|134|135|136|137|138|139|140|141|142|143|144|145"
    "|146|147|148|149|150|151|152|153|154|155|156|157|158|159|160|161|162|163|164|165|166|167|168|16"
    "9|170|171|172|173|174|175|176|177|178|179|180|181|182|183|184|185|186|187|188|189|190|191|192|1"
    "93|194|195|196|197|198|199|200|201|202|203|204|205|206|207|208|209|210|211|212|213|214|215|216|"
    "217|218|219|220|221|222|223|224|225|226|227|228|229|230|231|232|233|234|235|236|237|238|239|240"
    "|241|242|243|244|245|246|247|248|249|250|251|252|253|254|255|256|257|258|259|260|261|262|263|26"
    "4|265|266|267|268|269|270|271|272|273|274|275|276|277|278|279|280|281|282|283|284|285|286|287|2"
    "88|289|290|291|292|293|294|295|296|297|298|299|300|301|302|303|304|305|306|307|308|309|310|311|"
    "312|313|314|315|316|317|318|319|320|321|322|323|324|325|326|327|328|329|330|331|332|333|334|335"
    "|336|337|338|339|340|341|342|343|344|345|346|347|348|349|350|351|352|353|354|355|356|357|358|35"
    "9|360|361|362|363|364|365|366|367|368|369|370|371|372|373|374|375|376|377|378|379|380|381|382|3"
    "83|384|385|386|387|388|389|390|391|392|393|394|395|396|397|398|399|400|401|402|403|404|405|406|"
    "407|408|409|410|411|412|413|414|415|416|417|418|419|420|421|422|423|424|425|426|427|428|429|430"
    "|431|432|433|434|435|436|437|438|439|440|441|442|443|444|445|446|447|448|449|450|451|452|453|45"
    "4|455|456|457|458|459|460|461|462|463|464|465|466|467|468|469|470|471|472|473|474|475|476|477|4"
    "78|479|480|481|482|483|484|485|486|487|488|489|490|491|492|493|494|495|496|497|498|499|500";
constexpr std::string_view kSwanChoices3 =
    "Nearest|Bilinear|BilinearBinAlpha|JINC2|JINC2BinAlpha|xBR|xBRBinAlpha|MMPX|MMPXBinAlpha|MMPX30|"
    "MMPX30BinAlpha|MMPX32|MMPX32BinAlpha";
constexpr std::string_view kSwanChoices4 =
    "Nearest-Neighbor|Bilinear|Bilinear (No Edge Blending)|JINC2|JINC2 (No Edge Blending)|xBR|xBR "
    "(No Edge Blending)|MMPX Basic|MMPX Basic (No Edge Blending)|MMPX 3.0|MMPX 3.0 (No Edge "
    "Blending)|MMPX 3.2|MMPX 3.2 (No Edge Blending)";
constexpr std::string_view kSwanChoices5 =
    "64|128|256|384|512|768|1024|1536|2048|3072|4096|5120|6144|8192|12288|16384|24576|32768|49152|65"
    "535";
constexpr std::string_view kSwanChoices6 =
    "1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|34|35"
    "|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50";
constexpr std::string_view kSwanChoices7 =
    "-30|-29|-28|-27|-26|-25|-24|-23|-22|-21|-20|-19|-18|-17|-16|-15|-14|-13|-12|-11|-10|-9|-8|-7|-"
    "6|-5|-4|-3|-2|-"
    "1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30";
constexpr std::string_view kSwanChoices8 =
    "1.00|1.01|1.02|1.03|1.04|1.05|1.06|1.07|1.08|1.09|1.10|1.11|1.12|1.13|1.14|1.15|1.16|1.17|1.18|"
    "1.19|1.20|1.21|1.22|1.23|1.24|1.25|1.26|1.27|1.28|1.29|1.30|1.31|1.32|1.33|1.34|1.35|1.36|1.37|"
    "1.38|1.39|1.40|1.41|1.42|1.43|1.44|1.45|1.46|1.47|1.48|1.49|1.50";
constexpr std::string_view kSwanChoices9 =
    "0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|34|"
    "35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56|57|58|59|60|61|62|63|64|65|66"
    "|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|88|89|90|91|92|93|94|95|96|97|9"
    "8|99|100|101|102|103|104|105|106|107|108|109|110|111|112|113|114|115|116|117|118|119|120|121|12"
    "2|123|124|125|126";
constexpr std::string_view kSwanChoices10 =
    "0.50|0.51|0.52|0.53|0.54|0.55|0.56|0.57|0.58|0.59|0.60|0.61|0.62|0.63|0.64|0.65|0.66|0.67|0.68|"
    "0.69|0.70|0.71|0.72|0.73|0.74|0.75|0.76|0.77|0.78|0.79|0.80|0.81|0.82|0.83|0.84|0.85|0.86|0.87|"
    "0.88|0.89|0.90|0.91|0.92|0.93|0.94|0.95|0.96|0.97|0.98|0.99|1.00|1.01|1.02|1.03|1.04|1.05|1.06|"
    "1.07|1.08|1.09|1.10|1.11|1.12|1.13|1.14|1.15|1.16|1.17|1.18|1.19|1.20|1.21|1.22|1.23|1.24|1.25|"
    "1.26|1.27|1.28|1.29|1.30|1.31|1.32|1.33|1.34|1.35|1.36|1.37|1.38|1.39|1.40|1.41|1.42|1.43|1.44|"
    "1.45|1.46|1.47|1.48|1.49|1.50";
constexpr std::string_view kSwanChoices11 =
    "0.00|0.01|0.02|0.03|0.04|0.05|0.06|0.07|0.08|0.09|0.10|0.11|0.12|0.13|0.14|0.15|0.16|0.17|0.18|"
    "0.19|0.20|0.21|0.22|0.23|0.24|0.25|0.26|0.27|0.28|0.29|0.30|0.31|0.32|0.33|0.34|0.35|0.36|0.37|"
    "0.38|0.39|0.40|0.41|0.42|0.43|0.44|0.45|0.46|0.47|0.48|0.49|0.50|0.51|0.52|0.53|0.54|0.55|0.56|"
    "0.57|0.58|0.59|0.60|0.61|0.62|0.63|0.64|0.65|0.66|0.67|0.68|0.69|0.70|0.71|0.72|0.73|0.74|0.75|"
    "0.76|0.77|0.78|0.79|0.80|0.81|0.82|0.83|0.84|0.85|0.86|0.87|0.88|0.89|0.90|0.91|0.92|0.93|0.94|"
    "0.95|0.96|0.97|0.98|0.99";

constexpr ProfileField kSwanFields[] = {
    {Category::display, "Nostalgia mode",
     "Suppresses interface sounds and notifications during gameplay.",
     {}, "nostalgia", "0|1", "0",
     {}, "Off|On", false, SwanScope::global, -1},
    {Category::display, "Upscale filter (CPU)",
     "How pixels are smoothed when the picture is enlarged. Only with the CPU renderer.",
     {}, "upscale_filter", "0|1|2", "0",
     {}, "Sharp pixels|Smooth pixels (Scale2x)|xBR (smoothest)"},
    {Category::display, "Shader",
     "Gives the picture the look of a CRT TV, a handheld LCD or the analog NTSC signal. The most "
     "detailed ones are heavy.",
     {}, "shader", "0|1|5|6|7|8|9|10|12|2|13|14|15|16", "0",
     {}, "Off|LCD3x|NTSC 320px S-Video|NTSC 320px Composite|NTSC 256px S-Video|NTSC 256px Composite|CRT "
     "Lottes|CRT Pi|zfast LCD|CRT Royale Fast|CRT Royale|CRT Newpixie|CRT Hyllian NTSC|CRT Mattias"},
    {Category::display, "AMD FidelityFX Super Resolution",
     "Scales the picture to your screen before the shader, following the edges of the image, and "
     "sharpens it (AMD FSR 1).",
     {}, "fsr", "0|1", "0",
     {}, "Off|On"},
    {Category::display, "AMD FidelityFX CAS",
     "With the shader off: a light, contrast-aware sharpening (AMD FidelityFX CAS) that makes an "
     "upscaled picture crisper without halos.",
     {}, "sharpen", "0|1|2", "0",
     {}, "Off|Light|Strong"},
    {Category::display, "Crop black edges",
     "Hides the black lines many games leave at the top and bottom, which an old TV hid. Pair with "
     "Stretch to fill the screen.",
     {}, "crop_edges", "0|1|2", "0",
     {}, "Off|A little|More"},
    {Category::display, "Manual crop",
     "Ignores the crop mode and draws the whole picture, whose area you set yourself. Open the "
     "preview with Touchpad: Left/Right stretch or narrow the picture keeping its aspect ratio, "
     "Up/Down move it up or down, and L1/R1 left or right. Turn it off and everything is as it was.",
     {}, "manual_crop", "0|1", "0",
     {}, "Off|On"},
    {Category::display, "Generate frames",
     "Adds frames AMD FSR 3 makes between the game's own, so motion looks smoother. x2: one between "
     "each two, so 30 fps shows at 60 and, with Video output at 120 Hz, 60 fps shows at 120. x4: "
     "three between each two, only with Video output at 120 Hz: a 30 fps game shows at 120. With "
     "Video output at 60 Hz it only doubles. Each extra frame adds a little input lag. It works at "
     "once. Video output is changed above and applies the next time the app starts.",
     {}, "framegen", "0|1|2", "0",
     {}, "Off|x2|x4"},
    {Category::display, "Black frame insertion",
     "At 120 Hz, dims every other refresh for 60 Hz cores, including during fast forward and rewind. "
     "Clearer motion, but a darker picture and visible flicker. Set the amount with BFI intensity. "
     "Needs Video sync on and Generate frames off. Inactive at 60 Hz, for PAL games, and in menus.",
     {}, "black_frames", "0|1", "0",
     {}, "Off|On"},
    {Category::display, "BFI intensity",
     "How much the intervening frame is dimmed: 0% keeps full brightness (no BFI), 50% halves its "
     "brightness, and 100% makes it fully black. Default: 50%. Requires Black frame insertion on. "
     "Adjust with Left / Right.",
     {}, "black_frame_intensity", "0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|34|"
     "35|36|37|38|39|40|41|42|43|44|45|46|47|48|49|50|51|52|53|54|55|56|57|58|59|60|61|62|63|64|65|66"
     "|67|68|69|70|71|72|73|74|75|76|77|78|79|80|81|82|83|84|85|86|87|88|89|90|91|92|93|94|95|96|97|9"
     "8|99|100", "50",
     {}, ""},
    {Category::display, "Load HD textures",
     "Loads HD texture packs. Over FTP, go to /data/SwanStationPS5/cache/ and create the folder "
     "textures if it doesn't exist, then create your game's folder inside it, for example "
     "\"SCUS-94900\" (Crash Bandicoot), and put the pack's PNG files there. Needs the GPU renderer. "
     "Takes effect with the next game.",
     {}, "swanstation_TextureReplacements_EnableVRAMWriteReplacements",
     "false|true", "false",
     {}, "Off|On"},
    {Category::display, "Integer scaling",
     "Whole-number scale factors only: even pixels, black borders.",
     {}, "integer_scale", "0|1", "0",
     {}, "Off|On"},
    {Category::display, "Smooth final scaling",
     "Softens the last step up to your TV's resolution.",
     {}, "smooth", "0|1", "0",
     {}, "Off|On"},
    {Category::display, "Video output",
     "The refresh rate the picture is sent to your TV at: 60 Hz or 120 Hz. 120 Hz needs a TV that "
     "supports it; if not, it stays at 60 Hz. It takes effect the next time the app starts.",
     {}, "video_out", "0|1", "0",
     {}, "60 Hz|120 Hz", false, SwanScope::global, -1},
    {Category::display, "Video sync",
     "On: the game is synchronised to the screen: one frame per refresh, so motion is smoother, and "
     "the sound is sped up or slowed down by a hair (under 0.5 %), which may bring a barely "
     "noticeable change in pitch. Off: it is synchronised to the sound: the audio is exact, but now "
     "and then a frame is repeated or skipped. It only works when the screen's rate and the game's "
     "are nearly equal (60 Hz screen and an NTSC game); otherwise the sound sync is used.",
     {}, "frame_pacing", "0|1", "1",
     {}, "Off|On"},
    {Category::display, "CRT scanlines",
     "Dark lines between the picture's lines, like an old TV.",
     {}, "crt", "0|1|2", "0",
     {}, "Off|Light|Strong"},
    {Category::display, "Border",
     "What surrounds a 4:3 picture: black, the current background, or a TV.",
     {}, "border", "0|1|2", "0",
     {}, "Black|Current background|TV frame"},
    {Category::display, "Game artwork border",
     "Shows the game's own artwork around a 4:3 picture instead of the border, when there is one "
     "(downloaded with the covers).",
     {}, "bezel", "0|1", "0",
     {}, "Off|On"},
    {Category::display, "Brightness",
     "Makes the game picture darker or brighter, for dark games or a dim TV.",
     {}, "brightness", "0|1|2|3", "1",
     {}, "Darker|Normal|Brighter|Brightest"},
    {Category::display, "Colours",
     "Vivid: richer colours. Soft: gentler. Warm and Cool shift the tint. Black and white, for fun.",
     {}, "colour", "0|1|2|3|4|5", "0",
     {}, "Natural|Vivid|Soft|Warm|Cool|Black and white"},
    {Category::display, "Show FPS",
     "Frames per second in the corner while you play. If the game repeats pictures (a 30 fps game on "
     "a 60 fps core), its own rate shows in brackets: 60.0 FPS (game 30.0). While frames are being "
     "generated, the number is the frames you actually see: 100 FPS (game 25.0).",
     {}, "show_fps", "0|1", "0",
     {}, "Off|On"},
    {Category::graphics, "Renderer",
     "The GPU draws fast, with higher internal resolutions and the shaders. The CPU draws at native "
     "resolution only. Takes effect with the next game.",
     {}, "renderer", "0|1", "0",
     {}, "GPU (Recommended)|CPU"},
    {Category::graphics, "Internal resolution",
     "Draws 3D at a higher resolution: sharper polygons.",
     {}, "internal_scale", "1|2|3|4|5|6|7|8|9|10|11|12|13|14|15|16", "9",
     {}, "Native|2x|3x (720p)|4x|5x (1080p)|6x (1440p)|7x|8x|9x (4K)|10x|11x|12x|13x|14x|15x|16x"},
    {Category::graphics, "Upscale (CPU)",
     "Enlarges the picture before it is scaled to the screen. Only with the CPU renderer.",
     {}, "upscale", "1|2|3|4", "2",
     {}, "Off|2x|3x|4x"},
    {Category::graphics, "Precise geometry (PGXP)",
     "Stops polygons wobbling and textures warping.",
     {}, "pgxp", "0|1", "1",
     {}, "Off|On"},
    {Category::graphics, "True colour",
     "Draws in 32-bit colour, without the dot pattern or colour banding. Pairs well with a high "
     "internal resolution.",
     {}, "true_colour", "0|1", "1",
     {}, "Off|On"},
    {Category::graphics, "Supersampling",
     "At 4x or more: the big picture is averaged down to your TV's pixels, for a clean, stable image "
     "without shimmering. With the shader off.",
     {}, "supersampling", "0|1", "0",
     {}, "Off|On"},
    {Category::controller, "Controller",
     "DualShock gives games the analog sticks; some old games want the digital pad.",
     {}, "analog", "0|1", "1",
     {}, "Digital pad|DualShock (analog)"},
    {Category::controller, "Left stick as D-pad",
     "Lets the left stick move in games that only read the D-pad.",
     {}, "stick_dpad", "0|1|2", "0",
     {}, "Auto (digital games)|Always|Off"},
    {Category::controller, "Vibration",
     "Passes the game's rumble to your controller.",
     {}, "vibration", "0|1|2|3|4", "4",
     {}, "Off|25%|50%|75%|100%"},
    {Category::controller, "Light bar",
     "The controller's light: as the system sets it, blue/red/green/pink by player, the colour of the"
     " game's cover, or red in analog mode and off in digital.",
     {}, "lightbar", "0|1|2|3", "3",
     {}, "System|Player colours|Game cover colour|Analog mode"},
    {Category::controller, "Players",
     "Up to 4 with a multitap, for games that support it: each PS5 controller is a player.",
     {}, "multitap", "0|1", "0",
     {}, "1 or 2|Up to 4 (multitap)"},
    {Category::controller, "Dead zone",
     "Ignores small movements near the centre: raise it if a worn stick drifts on its own.",
     {}, "stick_deadzone", "0|1|2|3|4", "0",
     {}, "Off|5%|10%|15%|20%"},
    {Category::controller, "Stick response",
     "Precise: small moves stay small, for careful aiming. Quick: a little tilt goes far.",
     {}, "stick_response", "0|1|2", "0",
     {}, "Normal|Precise|Quick"},
    {Category::controller, "Rumble feel",
     "Classic as the game sends it; Soft is gentler; Punchy makes light hits easier to feel, and can "
     "shake the triggers too.",
     {}, "rumble_feel", "0|1|2|3", "0",
     {}, "Classic|Soft|Punchy|Punchy, in the triggers too"},
    {Category::controller, "Trigger effects",
     "The adaptive triggers. Automatic: R2 firms up like a gas pedal in racing games (when the NeGcon"
     " or the R2 / L2 swap is on) and clicks with a light gun. The others give L2 and R2 that feel in"
     " every game.",
     {}, "trigger_effects", "0|1|2|3|4|5", "1",
     {}, "Off|Automatic|Click|Light click|Firm|Buzz"},
    {Category::controller, "Swap R2 / L2 with Cross / Square",
     "In every game, R2 and Cross swap places, and so do L2 and Square. Handy in racing games where "
     "Cross is the gas and Square the brake (Gran Turismo, Ridge Racer...): the triggers accelerate "
     "and brake.",
     {}, "racing_triggers", "0|1", "0",
     {}, "Off|On"},
    {Category::controller, "NeGcon in compatible games",
     "Games that support Namco's NeGcon (racing games, Ace Combat...) use it: how far you press R2 "
     "and L2 counts, and the left stick steers.",
     {}, "negcon", "0|1", "0",
     {}, "Off|On"},
    {Category::controller, "Touchpad as a mouse",
     "Games that support the PlayStation Mouse (Discworld, Lemmings...): slide a finger on the "
     "Touchpad to move the pointer; R2 or Cross clicks, L2 or Circle right-clicks.",
     {}, "touch_mouse", "0|1", "0",
     {}, "Off|On"},
    {Category::controller, "Light gun",
     "GunCon and Justifier games: point the controller at the screen to aim (motion sensor), R2 "
     "fires, L2 reloads, R3 re-centres. Automatic turns it on in every game that supports a light "
     "gun.",
     {}, "lightgun", "0|1|2", "1",
     {}, "Automatic|Off|On"},
    {Category::audio, "Interface sound",
     "The click when you move through menus and the shelf.",
     {}, "ui_sound", "0|1|2|3|4|5", "0",
     {}, "Soft|Wood|Pop|Chime|Classic|Off", false, SwanScope::global, -1},
    {Category::audio, "Interface volume",
     "How loud the interface sounds are.",
     {}, "ui_volume", "0|1|2|3", "1",
     {}, "25%|50%|75%|100%", false, SwanScope::global, -1},
    {Category::achievements, "Unlock pop-ups",
     "The banner when you earn an achievement. Off only hides it: achievements still unlock.",
     {}, "ra_popups", "0|1", "1",
     {}, "Off|On", false, SwanScope::global, -1},
    {Category::achievements, "Unlock sound",
     "Plays a sound when an achievement unlocks. Needs Unlock pop-ups on, and it is silent in "
     "Nostalgia mode.",
     {}, "ra_popup_sound", "0|1", "1",
     {}, "Off|On", false, SwanScope::global, -1},
    {Category::achievements, "Pop-up style",
     "Banner: top right. Compact: a small line at the top. Big trophy: in the middle, like the PS5's.",
     {}, "ra_popup_style", "0|1|2", "0",
     {}, "Banner|Compact|Big trophy", false, SwanScope::global, -1},
    {Category::achievements, "Progress tracker",
     "The small card when a counted achievement moves (18/80 dragons).",
     {}, "ra_tracker", "0|1", "1",
     {}, "Off|On", false, SwanScope::global, -1},
    {Category::achievements, "Challenge indicators",
     "The badges of the achievements whose challenge is up (a condition you are meeting right now), "
     "also marked in the list.",
     {}, "ra_challenges", "0|1", "1",
     {}, "Off|On", false, SwanScope::global, -1},
    {Category::achievements, "Leaderboard tracker",
     "The live timer or value of a leaderboard attempt while you play (hardcore).",
     {}, "ra_lb_tracker", "0|1", "1",
     {}, "Off|On", false, SwanScope::global, -1},
    {Category::achievements, "Hardcore mode",
     "Earn hardcore achievements: save states and cheats are off. Turning it on restarts the game.",
     {}, "hardcore", "0|1", "0",
     {}, "Off|On", false, SwanScope::account, -1},
    {Category::display, "Manual crop width",
     "Width of the picture in percent. Requires Manual crop.",
     {}, "mc_w", kSwanChoices1, "100",
     {}, ""},
    {Category::display, "Manual crop height",
     "Height of the picture in percent. Requires Manual crop.",
     {}, "mc_h", kSwanChoices1, "100",
     {}, ""},
    {Category::display, "Manual crop X offset",
     "Offset of the picture in pixels. Requires Manual crop.",
     {}, "mc_x", kSwanChoices2, "0",
     {}, ""},
    {Category::display, "Manual crop Y offset",
     "Offset of the picture in pixels. Requires Manual crop.",
     {}, "mc_y", kSwanChoices2, "0",
     {}, ""},
    {Category::controller, "Game menu combination",
     "Controller shortcut for opening the SwanStation game menu.",
     {}, "menu_combo", "0|1|2", "1",
     {}, "Touchpad + R3|L3 + R3|Options + Touchpad", false, SwanScope::global, -1},
    {Category::controller, "Game menu hold time",
     "How long to hold the game menu shortcut.",
     {}, "menu_hold", "0|1|2", "1",
     {}, "Immediate|0.5 seconds|1 second", false, SwanScope::global, -1},
    {Category::controller, "Touchpad shortcuts",
     "Hold Touchpad and press R2 for fast forward, L2 for rewind, Square for a screenshot, Triangle "
     "for the timer or Circle to reset it.",
     {}, "", "", "",
     {}, "", false, SwanScope::info, -1},
    {Category::controller, "Player order",
     "Assign controllers in the running SwanStation session. Press Cross on each controller in player"
     " order.",
     {}, "", "", "",
     {}, "", false, SwanScope::info, -1},
    {Category::achievements, "RetroAchievements profile / sign in",
     "Opens the bundled account screen. Press Back there to return to Limitless.",
     {}, {}, {}, {}, {}, {}, false, SwanScope::info},
    {Category::achievements, "Signed in as",
     "The RetroAchievements account in the active SwanStation profile.",
     {}, "user", "", "",
     {}, "", false, SwanScope::account_info, -1},
    {Category::mapping, "Cross",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "0",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 0},
    {Category::mapping, "Square",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "1",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 1},
    {Category::mapping, "Select",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "2",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 2},
    {Category::mapping, "Start",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "3",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 3},
    {Category::mapping, "Up",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "4",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 4},
    {Category::mapping, "Down",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "5",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 5},
    {Category::mapping, "Left",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "6",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 6},
    {Category::mapping, "Right",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "7",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 7},
    {Category::mapping, "Circle",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "8",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 8},
    {Category::mapping, "Triangle",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "9",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 9},
    {Category::mapping, "L1",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "10",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 10},
    {Category::mapping, "R1",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "11",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 11},
    {Category::mapping, "L2",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "12",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 12},
    {Category::mapping, "R2",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "13",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 13},
    {Category::mapping, "L3",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "14",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 14},
    {Category::mapping, "R3",
     "PlayStation button sent when you press this controller button.",
     {}, "button_map", "-1|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15", "15",
     {}, "Nothing|Cross|Square|Select|Start|Up|Down|Left|Right|Circle|Triangle|L1|R1|L2|R2|L3|R3", false, SwanScope::game, 15},
    {Category::graphics, "Threaded Rendering (Software)",
     "Uses a second thread for drawing graphics. Currently only available for the software renderer.",
     {}, "swanstation_GPU_UseThread", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Use Software Renderer For Readbacks (Restart)",
     "Runs the software renderer in parallel for VRAM readbacks. Some games may require this to be "
     "enabled to produce proper framebuffer effects (e.g. motion blur, battle swirls ect.), or "
     "otherwise fix corrupted textures when using the hardware renderers. Requires the core to be "
     "restarted to apply.",
     {}, "swanstation_GPU_UseSoftwareRendererForReadbacks", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Multisample Antialiasing",
     "Uses multisample antialiasing for rendering 3D objects. Can smooth out jagged edges on polygons"
     " at a lower cost to performance compared to increasing the resolution scale, but may be more "
     "likely to cause rendering errors in some games.",
     {}, "swanstation_GPU_MSAA", "1|2|4|8|16|32|2-ssaa|4-ssaa|8-ssaa|16-ssaa|32-ssaa", "1",
     {}, "Disabled|2x MSAA|4x MSAA|8x MSAA|16x MSAA|32x MSAA|2x SSAA|4x SSAA|8x SSAA|16x SSAA|32x SSAA"},
    {Category::graphics, "Scaled Dithering",
     "Scales the dithering pattern with the internal rendering resolution, making it less noticeable."
     " Usually safe to enable.",
     {}, "swanstation_GPU_ScaledDithering", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Disable Interlacing",
     "Disables interlaced rendering and display in the GPU. Some games can render in 480p this way, "
     "but others will break.",
     {}, "swanstation_GPU_DisableInterlacing", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Force NTSC Timings",
     "Forces PAL games to run at NTSC timings, i.e. 60hz. Some PAL games will run at their \"normal\" "
     "speeds, while others will break.",
     {}, "swanstation_GPU_ForceNTSCTimings", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Force 4:3 For 24-Bit Display",
     "Switches back to 4:3 display aspect ratio when displaying 24-bit content, usually FMVs.",
     {}, "swanstation_Display_Force4_3For24Bit", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Chroma Smoothing For 24-Bit Display",
     "Smooths out blockyness between colour transitions in 24-bit content, usually FMVs. Only applies"
     " to the hardware renderers.",
     {}, "swanstation_GPU_ChromaSmoothing24Bit", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::display, "Texture Filtering",
     "Smooths out the blockyness of magnified textures on 3D object by using bilinear filtering. Will"
     " have a greater effect on higher resolution scales. Only applies to the hardware renderers.",
     {}, "swanstation_GPU_TextureFilter", kSwanChoices3, "Nearest",
     {}, kSwanChoices4},
    {Category::display, "Sprite Texture Filtering",
     "Smooths out the blockyness of magnified textures on 2D objects. Will have a greater effect on "
     "higher resolution scales. Only applies to the hardware renderers.",
     {}, "swanstation_GPU_SpriteTextureFilter", kSwanChoices3, "Nearest",
     {}, kSwanChoices4},
    {Category::display, "Widescreen Hack",
     "Increases the field of view from 4:3 to the chosen display aspect ratio in 3D games. For 2D "
     "games, or games which use pre-rendered backgrounds, this enhancement will not work as expected.",
     {}, "swanstation_GPU_WidescreenHack", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Culling Correction",
     "Increases the precision of polygon culling, reducing the number of holes in geometry. Requires "
     "geometry correction enabled.",
     {}, "swanstation_GPU_PGXPCulling", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Perspective Correct Textures",
     "Uses perspective-correct interpolation for texture coordinates, straightening out warped "
     "textures. Requires geometry correction enabled.",
     {}, "swanstation_GPU_PGXPTextureCorrection", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Perspective Correct Colors",
     "Uses perspective-correct interpolation for vertex colors, which can improve visuals in some "
     "games, but cause rendering errors in others. Requires geometry correction enabled.",
     {}, "swanstation_GPU_PGXPColorCorrection", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Disable on 2D Polygons",
     "Uses native (integer) coordinates for polygons that PGXP cannot give precise geometry for in "
     "full, such as 2D elements drawn as polygons. Can fix flickering or misaligned menus and HUDs.",
     {}, "swanstation_GPU_PGXPDisableOn2DPolygons", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Transparent Depth Test",
     "Also tests transparent polygons against the PGXP depth buffer, so they are ordered correctly "
     "with it. May cause transparent polygons to disappear in some games. Requires the PGXP depth "
     "buffer.",
     {}, "swanstation_GPU_PGXPTransparentDepthTest", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Depth Buffer",
     "Attempts to reduce polygon Z-fighting by testing pixels against the depth values from PGXP. Low"
     " compatibility, but can work well in some games. Requires geometry correction enabled.",
     {}, "swanstation_GPU_PGXPDepthBuffer", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Vertex Cache",
     "Uses screen coordinates as a fallback when tracking vertices through memory fails. May improve "
     "PGXP compatibility.",
     {}, "swanstation_GPU_PGXPVertexCache", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP CPU Mode",
     "Tries to track vertex manipulation through the CPU. Some games require this option for PGXP to "
     "be effective. Very slow, and incompatible with the recompiler.",
     {}, "swanstation_GPU_PGXPCPU", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Preserve Projection Precision",
     "Enables additional precision for PGXP. May improve visuals in some games but break others.",
     {}, "swanstation_GPU_PGXPPreserveProjFP", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "PGXP Geometry Tolerance",
     "Ignores precise positions if the difference exceeds this threshold.",
     {}, "swanstation_GPU_PGXPTolerance", "-1.0|0.5|1.0|1.5|2.0|2.5|3.0|3.5|4.0|4.5|5.0|5.5|6.0|6.5|7.0|7.5|8.0|8.5|9.0|9.5|10.0", "-1.0",
     {}, "None|0.5 pixels|1.0 pixels|1.5 pixels|2.0 pixels|2.5 pixels|3.0 pixels|3.5 pixels|4.0 "
     "pixels|4.5 pixels|5.0 pixels|5.5 pixels|6.0 pixels|6.5 pixels|7.0 pixels|7.5 pixels|8.0 "
     "pixels|8.5 pixels|9.0 pixels|9.0 pixels|10.0 pixels"},
    {Category::graphics, "PGXP Depth Clear Threshold",
     "Sets the threshold for the PGXP Depth Buffer.",
     {}, "swanstation_GPU_PGXPDepthClearThreshold", kSwanChoices5, "4096",
     {}, ""},
    {Category::display, "Aspect ratio",
     "Sets the aspect ratio of the picture. Auto uses the game's own; Stretch to Fill uses the whole "
     "screen.",
     {}, "swanstation_Display_AspectRatio", "Auto|Stretch|4:3|16:9|19:9|20:9|21:9|16:10|PAR 1:1|Custom", "4:3",
     {}, "Auto (Game Native)|Stretch to Fill|4:3|16:9|19:9|20:9|21:9|16:10|PAR 1:1|Custom"},
    {Category::display, "Custom Aspect Ratio Numerator",
     "Sets the numerator for the custom aspect ratio, e.g. 4 in 4:3.",
     {}, "swanstation_Display_CustomAspectRatioNumerator", kSwanChoices6, "4",
     {}, ""},
    {Category::display, "Custom Aspect Ratio Denominator",
     "Sets the denominator for the custom aspect ratio, e.g. 3 in 4:3.",
     {}, "swanstation_Display_CustomAspectRatioDenominator", kSwanChoices6, "3",
     {}, ""},
    {Category::display, "Crop Mode",
     "Changes how much of the image is cropped. Some games display garbage in the overscan area which"
     " is typically hidden.",
     {}, "swanstation_Display_CropMode", "None|Overscan|Borders", "Overscan",
     {}, "None|Only Overscan Area|All Borders"},
    {Category::display, "Downsampling",
     "Downsamples the rendered image prior to displaying it. Can improve overall image quality in "
     "mixed 2D/3D games, but should be disabled for pure 3D games. Only applies to the hardware "
     "renderers.",
     {}, "swanstation_GPU_DownsampleMode", "Disabled|Box|Adaptive", "Disabled",
     {}, "Disabled|Box (Downsample 3D/Smooth All)|Adaptive (Preserve 3D/Smooth 2D)"},
    {Category::display, "Shader Precompilation",
     "Controls when the hardware renderer's batch fragment shaders are compiled. 'Lazy' (default) "
     "compiles them on a background thread while gameplay starts immediately; the previous frontend-"
     "blocking behaviour is preserved as 'Enabled'. 'Disabled' skips precompilation entirely and "
     "compiles each shader on the main thread the first time the game actually dispatches a draw "
     "using it - lowest startup latency, but brief stutters can occur during early gameplay when new "
     "shader permutations are encountered. Changing the texture filter recompiles the matrix and pays"
     " this cost again.",
     {}, "swanstation_GPU_ShaderPrecompile", "Lazy|Enabled|Disabled", "Lazy",
     {}, "Lazy (background thread, default)|Enabled (block until done, like old behaviour)|Disabled "
     "(compile on first use)"},
    {Category::display, "Display OSD Messages",
     "Shows on-screen messages generated by the core.",
     {}, "swanstation_Display_ShowOSDMessages", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::display, "Display Active Start Offset",
     "Pads or crops off lines from the left of the displayed image.",
     {}, "swanstation_Display_ActiveStartOffset", kSwanChoices7, "0",
     {}, ""},
    {Category::display, "Display Active End Offset",
     "Pads or crops off lines from the right of the displayed image.",
     {}, "swanstation_Display_ActiveEndOffset", kSwanChoices7, "0",
     {}, ""},
    {Category::display, "Display Line Start Offset",
     "Pads or crops off lines from the top of the displayed image.",
     {}, "swanstation_Display_LineStartOffset", kSwanChoices7, "0",
     {}, ""},
    {Category::display, "Display Line End Offset",
     "Pads or crops off lines from the bottom of the displayed image.",
     {}, "swanstation_Display_LineEndOffset", kSwanChoices7, "0",
     {}, ""},
    {Category::controller, "Memory Card 1 Type (Restart)",
     "Sets the type of memory card for Slot 1. Restart the core when switching formats. 'Shared "
     "Between All Games' and both 'Separate Card Per Game' options may be used for legacy purposes, "
     "and are unsupported. 'Libretro' (.srm) and 'Separate Card Per Game (Game Title)' (.mcd) saves "
     "have internally identical formats and can be converted between one another via renaming the "
     "extension and removing/adding the slot number (_1)",
     {}, "swanstation_MemoryCards_Card1Type", "Libretro|Shared|PerGame|PerGameTitle|None", "Libretro",
     {}, "Libretro (Default)|Shared Between All Games|Separate Card Per Game (Game Code)|Separate Card "
     "Per Game (Game Title)|No Memory Card"},
    {Category::controller, "Memory Card 2 Type",
     "Sets the type of memory card for Slot 2.",
     {}, "swanstation_MemoryCards_Card2Type", "None|Shared|PerGame|PerGameTitle", "None",
     {}, "No Memory Card|Shared Between All Games|Separate Card Per Game (Game Code)|Separate Card Per "
     "Game (Game Title)"},
    {Category::controller, "Use Single Card For Playlist",
     "When using a playlist (m3u) and per-game (title) memory cards, a single memory card will be "
     "used for all discs. If unchecked, a separate card will be used for each disc.",
     {}, "swanstation_MemoryCards_UsePlaylistTitle", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::controller, "Analog Mode Combo",
     "Sets the combo used to toggle analog mode.",
     {}, "swanstation_Controller_AnalogCombo", "1|2|3|4|5|6|7|8|9|10|11", "3",
     {}, "L1 + R1 + L3 + R3|L1 + L2 + R1 + R2 + Options + Touchpad|L1 + R1 + Touchpad|L1 + R1 + "
     "Options|L1 + R1 + L3|L1 + R1 + R3|L2 + R2 + Touchpad|L2 + R2 + Options|L2 + R2 + L3|L2 + R2 + "
     "R3|L3 + R3"},
    {Category::controller, "GunCon Show Crosshair",
     "Show a crosshair when the input device is set to 'Namco GunCon'.",
     {}, "swanstation_Controller_ShowCrosshair", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::controller, "Controller 1 Force Analog Mode",
     "Forces analog mode to be always on. May cause issues with some games. Only use this option for "
     "games that support analog mode but do not automatically enable it themselves. When disabled, "
     "analog mode can be toggled by pressing and holding the DualShock Analog Mode Combo.",
     {}, "swanstation_Controller1_ForceAnalog", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::controller, "Controller 1 Analog Axis Scale",
     "Sets the analog stick axis scaling factor.",
     {}, "swanstation_Controller1_AxisScale", kSwanChoices8, "1.33",
     {}, ""},
    {Category::controller, "Controller 1 Vibration Bias",
     "Applies an offset to vibration intensities, higher values will make smaller vibrations more "
     "noticable.",
     {}, "swanstation_Controller1_VibrationBias", kSwanChoices9, "8",
     {}, ""},
    {Category::controller, "Controller 1 Lightgun X Scale",
     "Scales X coordinates relative to the center of the screen.",
     {}, "swanstation_Controller1_XScale", kSwanChoices10, "1.00",
     {}, ""},
    {Category::controller, "Controller 1 Lightgun Y Scale",
     "Scales Y coordinates relative to the center of the screen.",
     {}, "swanstation_Controller1_YScale", kSwanChoices10, "1.00",
     {}, ""},
    {Category::controller, "Controller 1 NeGcon Steering Axis Deadzone",
     "Sets deadzone size for steering axis.",
     {}, "swanstation_Controller1_SteeringDeadzone", kSwanChoices11, "0.10",
     {}, ""},
    {Category::controller, "Controller 1 NeGcon Twist Response",
     "Sets the twist response type for the left analog stick. 'Quadratic' allows for greater "
     "precision than 'Linear' when making small movements, and is more suited for modern controllers,"
     " While 'Cubic' further increases small movement precision, but 'exaggerates' larger movements. "
     "'Linear' is generally only useful when using racing wheel peripherals.",
     {}, "swanstation_Controller1_TwistResponse", "linear|quadratic|cubic", "linear",
     {}, "Linear|Quadratic|Cubic"},
    {Category::controller, "Controller 2 Force Analog Mode",
     "Forces analog mode to be always on. May cause issues with some games. Only use this option for "
     "games that support analog mode but do not automatically enable it themselves. When disabled, "
     "analog mode can be toggled by pressing and holding the DualShock Analog Mode Combo.",
     {}, "swanstation_Controller2_ForceAnalog", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::controller, "Controller 2 Analog Axis Scale",
     "Sets the analog stick axis scaling factor.",
     {}, "swanstation_Controller2_AxisScale", kSwanChoices8, "1.33",
     {}, ""},
    {Category::controller, "Controller 2 Vibration Bias",
     "Applies an offset to vibration intensities, higher values will make smaller vibrations more "
     "noticable.",
     {}, "swanstation_Controller2_VibrationBias", kSwanChoices9, "8",
     {}, ""},
    {Category::controller, "Controller 2 Lightgun X Scale",
     "Scales X coordinates relative to the center of the screen.",
     {}, "swanstation_Controller2_XScale", kSwanChoices10, "1.00",
     {}, ""},
    {Category::controller, "Controller 2 Lightgun Y Scale",
     "Scales Y coordinates relative to the center of the screen.",
     {}, "swanstation_Controller2_YScale", kSwanChoices10, "1.00",
     {}, ""},
    {Category::controller, "Controller 2 NeGcon Steering Axis Deadzone",
     "Sets deadzone size for steering axis.",
     {}, "swanstation_Controller2_SteeringDeadzone", kSwanChoices11, "0.10",
     {}, ""},
    {Category::controller, "Controller 2 NeGcon Twist Response",
     "Sets the twist response type for the left analog stick. 'Quadratic' allows for greater "
     "precision than 'Linear' when making small movements, and is more suited for modern controllers,"
     " While 'Cubic' further increases small movement precision, but 'exaggerates' larger movements. "
     "'Linear' is generally only useful when using racing wheel peripherals.",
     {}, "swanstation_Controller2_TwistResponse", "linear|quadratic|cubic", "linear",
     {}, "Linear|Quadratic|Cubic"},
    {Category::controller, "Controller 3 Force Analog Mode",
     "Forces analog mode to be always on. May cause issues with some games. Only use this option for "
     "games that support analog mode but do not automatically enable it themselves. When disabled, "
     "analog mode can be toggled by pressing and holding the DualShock Analog Mode Combo.",
     {}, "swanstation_Controller3_ForceAnalog", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::controller, "Controller 3 Analog Axis Scale",
     "Sets the analog stick axis scaling factor.",
     {}, "swanstation_Controller3_AxisScale", kSwanChoices8, "1.33",
     {}, ""},
    {Category::controller, "Controller 3 Vibration Bias",
     "Applies an offset to vibration intensities, higher values will make smaller vibrations more "
     "noticable.",
     {}, "swanstation_Controller3_VibrationBias", kSwanChoices9, "8",
     {}, ""},
    {Category::controller, "Controller 3 NeGcon Steering Axis Deadzone",
     "Sets deadzone size for steering axis.",
     {}, "swanstation_Controller3_SteeringDeadzone", kSwanChoices11, "0.10",
     {}, ""},
    {Category::controller, "Controller 3 NeGcon Twist Response",
     "Sets the twist response type for the left analog stick. 'Quadratic' allows for greater "
     "precision than 'Linear' when making small movements, and is more suited for modern controllers,"
     " While 'Cubic' further increases small movement precision, but 'exaggerates' larger movements. "
     "'Linear' is generally only useful when using racing wheel peripherals.",
     {}, "swanstation_Controller3_TwistResponse", "linear|quadratic|cubic", "linear",
     {}, "Linear|Quadratic|Cubic"},
    {Category::controller, "Controller 4 Force Analog Mode",
     "Forces analog mode to be always on. May cause issues with some games. Only use this option for "
     "games that support analog mode but do not automatically enable it themselves. When disabled, "
     "analog mode can be toggled by pressing and holding the DualShock Analog Mode Combo.",
     {}, "swanstation_Controller4_ForceAnalog", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::controller, "Controller 4 Analog Axis Scale",
     "Sets the analog stick axis scaling factor.",
     {}, "swanstation_Controller4_AxisScale", kSwanChoices8, "1.33",
     {}, ""},
    {Category::controller, "Controller 4 Vibration Bias",
     "Applies an offset to vibration intensities, higher values will make smaller vibrations more "
     "noticable.",
     {}, "swanstation_Controller4_VibrationBias", kSwanChoices9, "8",
     {}, ""},
    {Category::controller, "Controller 4 NeGcon Steering Axis Deadzone",
     "Sets deadzone size for steering axis.",
     {}, "swanstation_Controller4_SteeringDeadzone", kSwanChoices11, "0.10",
     {}, ""},
    {Category::controller, "Controller 4 NeGcon Twist Response",
     "Sets the twist response type for the left analog stick. 'Quadratic' allows for greater "
     "precision than 'Linear' when making small movements, and is more suited for modern controllers,"
     " While 'Cubic' further increases small movement precision, but 'exaggerates' larger movements. "
     "'Linear' is generally only useful when using racing wheel peripherals.",
     {}, "swanstation_Controller4_TwistResponse", "linear|quadratic|cubic", "linear",
     {}, "Linear|Quadratic|Cubic"},
    {Category::graphics, "Accurate Blending",
     "Blends transparent pixels the way the console does, in the shader, instead of with the GPU's "
     "own blending. It is used with one sample of MSAA and while the PGXP depth buffer is off. Only "
     "applies to the hardware renderers.",
     {}, "swanstation_GPU_AccurateBlending", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Close Gaps Between Polygons",
     "Draws solid polygons a little larger above 1x resolution, to close the gaps that show between "
     "them. Blended polygons and 2D rectangles are left as they are. Only applies to the hardware "
     "renderers.",
     {}, "swanstation_GPU_CloseGaps", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Exact Lines",
     "Draws lines the way the console's hardware does instead of approximating them. Only applies to "
     "the hardware renderers.",
     {}, "swanstation_GPU_ExactLines", "true|false", "true",
     {}, "Enabled|Disabled"},
    {Category::graphics, "HD Texture Blocks",
     "Uses the HD textures of a texture pack by the game's texture blocks. It does nothing when the "
     "game has no pack. Only applies to the hardware renderers.",
     {}, "swanstation_TextureReplacements_EnableTextureBlocks", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Dump Texture Blocks",
     "Writes out the texture blocks the game uses, for those who make texture packs. It slows the "
     "game down while it is on.",
     {}, "swanstation_TextureReplacements_DumpTextureBlocks", "true|false", "false",
     {}, "Enabled|Disabled"},
    {Category::graphics, "Dithering",
     "",
     {}, "dithering", "0|1", "1",
     {}, "Off|On"},
    {Category::performance, "CD read speed",
     "",
     {}, "cd_speed", "1|2|3|4|5|6|7|8|9|10", "1",
     {}, "Original|2×|3×|4×|5×|6×|7×|8×|9×|10×"},
    {Category::performance, "Run-ahead",
     "",
     {}, "run_ahead", "0|1|2|3|4|5|6|7|8|9|10", "0",
     {}, "Off|1 frame|2 frames|3 frames|4 frames|5 frames|6 frames|7 frames|8 frames|9 frames|10 frames"},
    {Category::performance, "Rewind",
     "",
     {}, "rewind", "0|1", "0",
     {}, "Off|On"},
    {Category::system, "Console region",
     "",
     {}, "region", "0|1|2|3", "0",
     {}, "Auto|NTSC-J (60 Hz)|NTSC-U (60 Hz)|PAL (50 Hz)"},
    {Category::system, "BIOS intro",
     "",
     {}, "boot_intro", "0|1", "1",
     {}, "Off|On"},
    {Category::game_fixes, "Game database fixes",
     "",
     {}, "game_fixes", "0|1", "1",
     {}, "Off|On"},
};
