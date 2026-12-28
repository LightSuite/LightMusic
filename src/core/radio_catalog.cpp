#include "radio_catalog.h"

namespace {

const std::vector<RadioCategory>& build_catalog()
{
    static const std::vector<RadioCategory> catalog = {
        RadioCategory{
            L"00s", L"00s", L"Y2K & noughties nostalgia",
            {
                RadioStation{ L"00s-1", L"2000er Hits", L"https://streambbr.ir-media-tec.com/2000er/mp3-192", L"mp3" },
                RadioStation{ L"00s-2", L"2010er Hits", L"https://stream.1a-webradio.de/saw-2010er/mp3-192", L"mp3" },
                RadioStation{ L"00s-3", L"AllZic Top", L"https://allzic01.ice.infomaniak.ch/allzic01.mp3", L"mp3" },
                RadioStation{ L"00s-5", L"iHeart 00s", L"https://stream.revma.ihrhls.com/zc6850", L"mp3" },
                RadioStation{ L"00s-6", L"MDRadio 2000", L"https://streams1.mdtradio.com:8443/MDTradio2000", L"mp3" },
                RadioStation{ L"00s-7", L"SAW 2000er", L"https://stream.1a-webradio.de/saw-2000er/mp3-128", L"mp3" },
                RadioStation{ L"00s-8", L"United Radio 2000", L"https://icy.unitedradio.it/R1012000.mp3", L"mp3" },
            },
        },
        RadioCategory{
            L"80s", L"80s", L"Retro synth & pop classics",
            {
                RadioStation{ L"80s-1", L"80s 80s Main", L"https://regiocast.streamabc.net/regc-80s80smweb2517500-mp3-192-1672667", L"mp3", L"https://images.80s80s.de/files/2022-11/80s80s_dinnerparty_web.png" },
                RadioStation{ L"80s-2", L"Rhythm 80s HQ", L"https://stream.mybroadbandradio.com/80srhythmhq", L"mp3" },
                RadioStation{ L"80s-4", L"80s Event", L"https://regiocast.streamabc.net/regc-80s80sevent026349418-mp3-192-6884259", L"mp3" },
                RadioStation{ L"80s-5", L"80s Dance Mix", L"https://regiocast.streamabc.net/regc-80s80sdm4383853-mp3-192-4947593", L"mp3" },
                RadioStation{ L"80s-6", L"80s Deutsch", L"https://regiocast.streamabc.net/regc-80s80sdeutsch9246502-mp3-192-4601709", L"mp3" },
                RadioStation{ L"80s-7", L"80s Soul", L"https://regiocast.streamabc.net/regc-80s80ssoul8277002-mp3-192-1187403", L"mp3" },
                RadioStation{ L"80s-8", L"80s Hip Hop", L"https://regiocast.streamabc.net/regc-80s80shiphop3449572-mp3-192-3635250", L"mp3" },
                RadioStation{ L"80s-9", L"80s Italo Hits", L"https://regiocast.streamabc.net/regc-80s80sitalohits4327678-mp3-192-4934150", L"mp3" },
                RadioStation{ L"80s-10", L"80s Rock", L"https://regiocast.streamabc.net/regc-80s80srock2191507-mp3-192-4255750", L"mp3" },
                RadioStation{ L"80s-12", L"80s Forever", L"https://s2.ssl-stream.com/listen/80s_forever/256.mp3", L"mp3", L"https://www.80sforever.radio/wp-content/uploads/2019/08/80sFOREVER-Logo_Radio_Block2_cmyk-1.jpg" },
                RadioStation{ L"80s-13", L"80s Mix Radio", L"https://80s-mix-radio.stream.laut.fm/80s-mix-radio", L"mp3", L"https://cdn.onlineradiobox.com/img/l/7/82797.v7.png" },
            },
        },
        RadioCategory{
            L"90s", L"90s", L"Nostalgia & throwback hits",
            {
                RadioStation{ L"90s-1", L"Heart 90s", L"https://ice-sov.musicradio.com/Heart90sMP3", L"mp3", L"https://www.heart.co.uk/assets_v4r/heart/img/favicon-196x196.png" },
                RadioStation{ L"90s-2", L"90s 90s Pop", L"https://regiocast.streamabc.net/regc-90s90spop4760822-mp3-128-3241396", L"mp3" },
                RadioStation{ L"90s-3", L"Nostalgie 90er", L"https://edge15.streamonkey.net/nostalgie-90er/stream/mp3", L"mp3" },
                RadioStation{ L"90s-7", L"ARN iHeart 10", L"https://28893.live.streamtheworld.com/ARN_IHRT10.mp3", L"mp3" },
            },
        },
        RadioCategory{
            L"test-iheart", L"iHeart", L"24/7 iHeartRadio streams",
            {
                RadioStation{ L"test-ih-1", L"Z100 New York", L"https://stream.revma.ihrhls.com/zc1469", L"aac" },
                RadioStation{ L"test-ih-10", L"Smells Like the 90s", L"https://stream.revma.ihrhls.com/zc6437", L"aac", L"http://www.iheart.com/favicon.ico" },
                RadioStation{ L"test-ih-11", L"Alt Rewind", L"https://stream.revma.ihrhls.com/zc6950", L"aac" },
                RadioStation{ L"test-ih-16", L"Beatles Now And Then", L"https://stream.revma.ihrhls.com/zc10023", L"aac" },
                RadioStation{ L"test-ih-19", L"Broadway", L"https://stream.revma.ihrhls.com/zc7378", L"aac" },
                RadioStation{ L"test-ih-21", L"90s Dance by Mix", L"https://playerservices.streamtheworld.com/api/livestream-redirect/ACIR11_s01AAC.aac", L"aacp", L"https://i.iheart.com/v3/re/new_assets/5c769b2fe7770a23546c3d7f" },
                RadioStation{ L"test-ih-22", L"Amor Solo Pop", L"https://playerservices.streamtheworld.com/api/livestream-redirect/ACIR03_s01AAC.aac", L"aacp", L"https://i.iheart.com/v3/re/new_assets/6230ca02be123875849470cd" },
            },
        },
        RadioCategory{
            L"test-181", L"181.fm", L"24/7 181.fm streams",
            {
                RadioStation{ L"test-181-1", L"181 The Beat HipHop", L"https://listen.181fm.com/181-beat_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-2", L"181 Highway Rock", L"https://listen.181fm.com/181-highway_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-3", L"181 80s HairBand", L"https://listen.181fm.com/181-hairband_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-4", L"181 The Buzz Alt Rock", L"https://listen.181fm.com/181-buzz_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-5", L"181 Rock 40", L"https://listen.181fm.com/181-rock40_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-6", L"181 Classic Buzz Alt", L"https://listen.181fm.com/181-classicbuzz_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-7", L"181 Techno Club", L"https://listen.181fm.com/181-technoclub_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-8", L"181 Party", L"https://listen.181fm.com/181-party_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-9", L"181 The Box Urban", L"https://listen.181fm.com/181-thebox_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-10", L"181 True RnB", L"https://listen.181fm.com/181-rnb_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-11", L"181 Mellow Gold", L"https://listen.181fm.com/181-mellow_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-12", L"181 Chilled Out", L"https://listen.181fm.com/181-chilled_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-13", L"181 Super 70s", L"https://listen.181fm.com/181-70s_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-14", L"181 90s Country", L"https://listen.181fm.com/181-90scountry_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-15", L"181 Old School HipHop", L"https://listen.181fm.com/181-oldschool_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-16", L"181 Awesome 80s", L"https://listen.181fm.com/181-awesome80s_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-17", L"181 HardRock", L"https://listen.181fm.com/181-hardrock_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-18", L"181 90s Alternative", L"https://listen.181fm.com/181-90salt_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-19", L"181 Eagle Classic", L"https://listen.181fm.com/181-eagle_128k.mp3", L"mp3", L"http://i.ibb.co/42fWKB1/EAGLE.jpg" },
                RadioStation{ L"test-181-20", L"181 Power Top 40", L"https://listen.181fm.com/181-power_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-21", L"181 90s Dance", L"https://listen.181fm.com/181-90sdance_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-22", L"181 Star 90s", L"https://listen.181fm.com/181-star90s_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-23", L"181 Lite 80s", L"https://listen.181fm.com/181-lite80s_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"test-181-24", L"181 Lite 90s", L"https://listen.181fm.com/181-lite90s_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-25", L"181 Rock 181", L"https://listen.181fm.com/181-rock_128k.mp3", L"mp3", L"http://www.181.fm/images/playerlanding/181.FM.jpg" },
                RadioStation{ L"test-181-26", L"181 Energy 93 Euro EDM", L"https://listen.181fm.com/181-energy93_128k.mp3", L"mp3" },
            },
        },
        RadioCategory{
            L"dnb", L"Drum & Bass", L"Fast breaks & deep bass",
            {
                RadioStation{ L"dnb-1", L"DNB Radio Main", L"https://trace.dnbradio.com/dnbradio_main.mp3", L"mp3" },
                RadioStation{ L"dnb-2", L"Full Spectrum Radio", L"https://fullspectrumradio.com:8000/fslisten", L"mp3" },
                RadioStation{ L"dnb-3", L"Drumbase Space", L"https://radio.drumbase.space/listen/drumbase.space/radio.mp3", L"mp3" },
                RadioStation{ L"dnb-4", L"Secure Streams DNB", L"https://securestreams6.autopo.st:2293/stream", L"mp3" },
                RadioStation{ L"dnb-5", L"DNB PG Live", L"https://misato.ru-hoster.com:8075/dnbpg_live", L"mp3" },
                RadioStation{ L"dnb-7", L"Dubplate FM DNB", L"https://sc2.dubplate.fm/radio/8030/dnb/uhifi", L"mp3" },
                RadioStation{ L"dnb-8", L"Netsky Radio", L"https://22973.live.streamtheworld.com/NETSKY_S01AAC.aac", L"aac" },
                RadioStation{ L"dnb-9", L"Zeno DnB", L"https://stream.zeno.fm/nsdoqepwn9cvv", L"mp3" },
            },
        },
        RadioCategory{
            L"hardstyle", L"Hardstyle", L"Hard electronic beats",
            {
                RadioStation{ L"hs-1", L"Hardstyle", L"https://stream.laut.fm/hardstyle", L"mp3" },
                RadioStation{ L"hs-2", L"Hardstyle & Hardcore", L"https://stream.laut.fm/hardstyle-and-hardcore", L"mp3" },
                RadioStation{ L"hs-3", L"Hardstyle Beatz FM", L"https://stream.laut.fm/hardstylebeatzfm", L"mp3" },
                RadioStation{ L"hs-4", L"Hardstyle FM", L"https://stream.laut.fm/hardstylefm", L"mp3" },
                RadioStation{ L"hs-5", L"Hardstyle Legion", L"https://stream.laut.fm/hardstylelegion", L"mp3" },
            },
        },
        RadioCategory{
            L"jazz", L"Jazz", L"Smooth & soulful classics",
            {
                RadioStation{ L"jazz-1", L"Jazz FM", L"https://jazz.stream.laut.fm/jazz", L"mp3", L"https://media.bauerradio.com/image/upload/c_crop,g_custom/v1611760753/brand_manager/stations/opvujcfdxb0moorzdjl6.png" },
                RadioStation{ L"jazz-2", L"Teploe Jazz", L"https://listen.teploe.net:8001/jazz", L"mp3" },
                RadioStation{ L"jazz-3", L"Jazz FM 91", L"https://jazzfm91.streamb.live/SB00024", L"mp3" },
                RadioStation{ L"jazz-4", L"KSDS Jazz", L"https://ksds-ice.streamguys1.com/ksds.mp3", L"mp3", L"https://www.jazz88.org/images/buttons/Jz80.png" },
                RadioStation{ L"jazz-5", L"Jazz Radio Co", L"https://streaming.radio.co/s774887f7b/listen", L"mp3" },
                RadioStation{ L"jazz-6", L"KWMU Jazz", L"https://kwmu2-ice.streamguys1.com/jazz-128", L"mp3" },
                RadioStation{ L"jazz-7", L"Musorok Jazzy", L"https://radio.musorok.org/listen/jazzy/jazzy.mp3", L"mp3", L"https://jazzy.hu/apple-icon-180x180.png" },
            },
        },
        RadioCategory{
            L"jungle", L"Jungle", L"Fast breakbeats & dark bass",
            {
                RadioStation{ L"jng-1", L"Future Drum Radio", L"https://futuredr.radioca.st/stream?type=http&nocache=3338", L"mp3" },
                RadioStation{ L"jng-3", L"Zeno Jungle", L"https://stream.zeno.fm/c15bu3wqgy8uv", L"mp3" },
            },
        },
        RadioCategory{
            L"linkin-park", L"Linkin Park", L"Hybrid Theory to Living Things",
            {
                RadioStation{ L"lp-1", L"NRJ Linkin Park", L"https://streaming.nrjaudio.fm/ouvfbfoarp52", L"mp3", L"https://www.radio.net/300/nrjlinkinpark.jpeg?version=9ec7666b0204107fd6befaf6e99299f6a38aaff9" },
                RadioStation{ L"lp-2", L"Rus Radio LP", L"https://rusradio.hostingradio.ru/linkinpark96.aacp", L"aacp" },
            },
        },
        RadioCategory{
            L"liquid", L"Liquid", L"Smooth liquid funk vibes",
            {
                RadioStation{ L"liq-2", L"Record Liquid Funk", L"https://online.radiorecord.com.ua/liquidfunk", L"mp3" },
                RadioStation{ L"liq-3", L"101.ru Liquid Funk", L"https://srv01.gpmradio.ru/stream/pro/aac/64/272", L"aac" },
                RadioStation{ L"liq-4", L"Zeno Liquid DnB", L"https://stream.zeno.fm/ug59eq099yzuv", L"mp3" },
                RadioStation{ L"liq-10", L"Record Neurofunk", L"https://radiorecord.hostingradio.ru/neurofunk96.aacp", L"aacp", L"https://radiorecord.ru/icons/apple-touch-icon.png" },
            },
        },
        RadioCategory{
            L"metallica", L"Metallica", L"Master of Puppets & beyond",
            {
                RadioStation{ L"met-1", L"Radio Bob Metallica", L"https://regiocast.streamabc.net/regc-radiobobmetallica3164584-mp3-192-3532789", L"mp3" },
                RadioStation{ L"met-2", L"Radio 21 Singer/Songwriter", L"https://radio21.streamabc.net/radio21-singersongwriter-mp3-256-5927370", L"mp3" },
            },
        },
        RadioCategory{
            L"nu-metal", L"Nu Metal", L"Heavy riffs & rap vocals",
            {
                RadioStation{ L"nm-2", L"Hotmix Metal", L"https://streaming.hotmixradio.fr/hotmix-metal-en-mp3", L"mp3", L"https://cdn.hotmixradio.com/hotmix-metal-en-mp3.jpg" },
                RadioStation{ L"nm-3", L"Boarisch Metal", L"https://boarischguadmetal.stream.laut.fm/boarischguad_metal", L"mp3" },
                RadioStation{ L"nm-4", L"Radio Bob Nu Metal", L"https://regiocast.streamabc.net/regc-radiobobnumetal-mp3-192-3677695", L"mp3" },
                RadioStation{ L"nm-5", L"FluxFM Metal", L"https://fluxfm.streamabc.net/flx-metalfm-mp3-320-9154971", L"mp3" },
                RadioStation{ L"nm-6", L"Rock24 FM", L"https://rock24fm.stream.laut.fm/rock24fm", L"mp3" },
                RadioStation{ L"nm-7", L"Terminus Mainz", L"https://terminus-mainz.stream.laut.fm/terminus-mainz", L"mp3" },
            },
        },
        RadioCategory{
            L"rammstein", L"Rammstein", L"Industrial metal power",
            {
                RadioStation{ L"ram-1", L"Radio 21 Rammstein", L"https://radio21.streamabc.net/radio21-rammstein-mp3-192-3002006", L"mp3" },
                RadioStation{ L"ram-2", L"Rus Radio Rammstein", L"https://rusradio.hostingradio.ru/rammstein96.aacp", L"aacp" },
            },
        },
        RadioCategory{
            L"rap", L"Rap", L"Hip hop & urban beats",
            {
                RadioStation{ L"rap-2", L"Black Beats", L"https://mp3.planetradio.de/plrchannels/blackbeats.mp3", L"mp3" },
                RadioStation{ L"rap-3", L"Rap de Unden Glick", L"https://stream.laut.fm/rapdeundenglich", L"mp3" },
                RadioStation{ L"rap-4", L"RTL Black", L"https://stream.104.6rtl.com/rtl-black/mp3-128", L"mp3" },
                RadioStation{ L"rap-5", L"DJ Quantize AutoDJ", L"http://cast.djquantize.com:8009/autodj", L"mp3" },
                RadioStation{ L"rap-6", L"DJ Quantize Stream", L"http://cast.djquantize.com:8009/stream", L"mp3" },
            },
        },
        RadioCategory{
            L"techno", L"Techno", L"Underground electronic beats",
            {
                RadioStation{ L"tech-2", L"Silberp Radio", L"https://silberp.stream.laut.fm/silberp", L"mp3" },
                RadioStation{ L"tech-3", L"Technolovers Psy", L"https://0nlineradio.stream13.radiohost.de/technolovers-psytrance", L"mp3" },
                RadioStation{ L"tech-4", L"Darkmind Radio", L"https://darkmindradio.stream.laut.fm/darkmindradio", L"mp3" },
                RadioStation{ L"tech-5", L"Only Bass", L"https://onlybass.stream.laut.fm/onlybass", L"mp3" },
            },
        },
        RadioCategory{
            L"ar", L"Argentina", L"Top stations from Argentina",
            {
                RadioStation{ L"ar-1", L"Aspen 102.3", L"https://playerservices.streamtheworld.com/api/livestream-redirect/ASPEN.mp3", L"mp3" },
                RadioStation{ L"ar-2", L"La 100 - 99.9 FM - Grupo Clar\u00edn - Buenos Aires, Argentina", L"https://playerservices.streamtheworld.com/api/livestream-redirect/FM999_56.mp3", L"mp3", L"http://cdn-profiles.tunein.com/s6984/images/logod.jpg" },
                RadioStation{ L"ar-3", L"Radio Rivadavia", L"https://playerservices.streamtheworld.com/api/livestream-redirect/RIVADAVIA.mp3", L"mp3" },
                RadioStation{ L"ar-4", L"La Popu 92.3", L"https://playerservices.streamtheworld.com/api/livestream-redirect/lapopu.mp3?dist=c3-web", L"mp3", L"https://www.lapopu.com.ar/img/favicon.png" },
                RadioStation{ L"ar-5", L"planeta cuarteto, Villa Carlos Paz 100.3 FM", L"https://streaming.radiosenlinea.com.ar:10763/live", L"mp3" },
                RadioStation{ L"ar-6", L"Radio Nacional Folklorica 98.7", L"http://sa.mp3.icecast.magma.edge-access.net:7200/sc_rad38", L"mp3" },
                RadioStation{ L"ar-7", L"La Radio De Los Lentos", L"https://01.solumedia.com.ar:7828/stream", L"aac" },
                RadioStation{ L"ar-8", L"Radio Boing 97.3 Rosario", L"https://streaming.redboing.com/radio/8000/radio.aac", L"mp3", L"https://i0.wp.com/www.redboing.com/wp-content/uploads/2021/01/cropped-iso-4.png?fit=180%2c180&#038;ssl=1" },
                RadioStation{ L"ar-9", L"La Popu", L"https://liveradio.mediainbox.net/popular.mp3", L"mp3", L"https://www.lapopu.com.ar/img/favicon.png" },
                RadioStation{ L"ar-10", L"Nacional Cl\u00e1sica fm 96.7", L"http://sa.mp3.icecast.magma.edge-access.net:7200/sc_rad37", L"mp3" },
                RadioStation{ L"ar-11", L"FM Millenium 106.7", L"https://sonicpanel.hostradios.com/8002/stream", L"aac", L"https://fmmilenium.com.ar/wp-content/uploads/2019/06/cropped-logo-180x180.png" },
                RadioStation{ L"ar-12", L"ROCK & METAL", L"https://cesarradio.realserver.es/listen/rock_y_metal/radio.mp3", L"mp3", L"https://i.pinimg.com/736x/cd/fa/41/cdfa4183ecd08577e20eb2932617a414.jpg" },
                RadioStation{ L"ar-13", L"D Sports Radio", L"http://26483.live.streamtheworld.com/DSPORTSRADIO_SC", L"mp3", L"https://dsportsradio-assets.tadevel-cdn.com/62bf627721e9e4e221528ca9/720.webp" },
                RadioStation{ L"ar-14", L"Radio Nacional Rock 93.7", L"http://sa.mp3.icecast.magma.edge-access.net:7200/sc_rad39", L"mp3" },
                RadioStation{ L"ar-15", L"Metro 95.1", L"https://playerservices.streamtheworld.com/api/livestream-redirect/METRO.mp3", L"mp3", L"https://cdn-profiles.tunein.com/s25987/images/logog.jpg" },
                RadioStation{ L"ar-16", L"LOS40 Argentina", L"https://frontend.radiohdvivo.com/los40/live?dist=los40-web-live_streaming_play", L"mp3", L"https://lh3.googleusercontent.com/pw/AP1GczP6A5fU61BwITJ4aQjxjgjwh-8_Q_la-53jBYgq2TILGKYotr5Xc1t7VjReeGkZnCjGzWumgwOAZecpgLyd31kgoqQO9bptT7onkonCDqq1Q_3fzGcHNm5AMexuyOL5bczFy1wc35Pa5bfF5p28j0Gy=w1024-h1024-s-no-gm?authuser=0" },
                RadioStation{ L"ar-17", L"Vinilo Mix", L"https://audiopanel.com.ar:8010/radio.aac", L"aac" },
                RadioStation{ L"ar-18", L"Cadena 3 Cordoba", L"https://liveradio.mediainbox.net/radio3.mp3", L"mp3", L"https://www.cadena3.com/img/logo.png" },
                RadioStation{ L"ar-19", L"La Nacion Mas Musica 104.9", L"https://stream.radio.co/s2ed3bec0a/listen", L"mp3" },
                RadioStation{ L"ar-20", L"Radio Mitre Patagonia - FM 90.5", L"https://sc.host-live.com:10810/stream", L"mp3", L"https://radiomitrepatagonia.com/sitepad-data/uploads/2023/07/Disen%CC%83o-sin-ti%CC%81tulo-1.png" },
                RadioStation{ L"ar-21", L"Hechos de Tango Radio Online", L"https://argentina.republicahosting.com:1376/live", L"mp3", L"https://ui-avatars.com/api/?name=Hechos+de+Tango+Radio+Online&background=1d4f91&color=fff&size=128&format=png&rounded=true&bold=true" },
                RadioStation{ L"ar-22", L"Radio Disney Argentina 94.3. Ciudad de Buenos Aires", L"https://playerservices.streamtheworld.com/api/livestream-redirect/DISNEY_ARG_BA.mp3", L"mp3" },
                RadioStation{ L"ar-23", L"Bar de Blues Radio", L"https://streamingraddios.online/proxy/bardeblues?mp=/stream", L"mp3" },
                RadioStation{ L"ar-24", L"Master Classics Rock & Pop Hits", L"https://sc.host-live.com/8182/stream", L"mp3" },
                RadioStation{ L"ar-25", L"FM Centro 100.7", L"https://tolkien.republicahosting.net:2378/live", L"mp3", L"https://www.radiofmcentro.com/icons/icon-192x192.png" },
                RadioStation{ L"ar-26", L"Radio Argentina - AM 570", L"http://server.laradio.online:25224/live.mp3", L"mp3", L"https://belgrano570.com.ar/wp-content/uploads/2021/09/cropped-fav_ico-180x180.png" },
                RadioStation{ L"ar-27", L"AM 550 LA PRIMERA", L"https://sonic.host-live.com:10851/stream", L"mp3", L"https://www.am550laprimera.com/images/custom/logo-header.jpg?_v=110" },
                RadioStation{ L"ar-28", L"Radio 5: Mitre AM790", L"https://radio.eduneu.eu:8040/radio.mp3", L"mp3", L"https://radio.eduneu.eu/static/uploads/radio5/album_art.1740739174.jpg" },
                RadioStation{ L"ar-29", L"Radio Splendid AM 900", L"https://playerservices.streamtheworld.com/api/livestream-redirect/AM990.mp3", L"mp3", L"https://ftp.la990.com.ar/images/share23.png" },
                RadioStation{ L"ar-30", L"LU5 AM 600", L"https://live.lu5am.com:8443/LU5?type=.mp3&amp;_=1", L"mp3", L"https://radioarg.net/storage/radios/7775/9897/conversions/radio-lu5-am600-lg.webp" },
            },
        },
        RadioCategory{
            L"us", L"USA", L"Top stations from USA",
            {
                RadioStation{ L"us-1", L"Classic Vinyl HD", L"https://icecast.walmradio.com:8443/classic", L"mp3", L"https://icecast.walmradio.com:8443/classic.jpg" },
                RadioStation{ L"us-2", L"Radio Paradise Main Mix (EU) 320k AAC", L"http://stream-uk1.radioparadise.com/aac-320", L"aac", L"https://radioparadise.com/apple-touch-icon.png" },
                RadioStation{ L"us-3", L"101 SMOOTH JAZZ", L"http://jking.cdnstream1.com/b22139_128mp3", L"mp3", L"http://101smoothjazz.com/favicon.ico" },
                RadioStation{ L"us-4", L"WALM 2 HD", L"https://icecast.walmradio.com:8443/walm2", L"mp3", L"https://icecast.walmradio.com:8443/walm.jpg" },
                RadioStation{ L"us-5", L"NPR 24 Hour Program Stream", L"http://npr-ice.streamguys1.com/live.mp3", L"mp3", L"https://static-assets.npr.org/static/images/favicon/favicon-96x96.png" },
                RadioStation{ L"us-6", L"Pulse 102.7 FM (The Hits)", L"https://a10.asurahosting.com:7100/radio.mp3", L"mp3", L"https://lh3.googleusercontent.com/d/1EOvcpUDvnCzHE0D9fgaoxP-FgmVAYOil" },
                RadioStation{ L"us-7", L"Your Classical - Relax", L"http://relax.stream.publicradio.org/relax.mp3", L"mp3", L"http://www.yourclassical.org/apple-touch-icon.png" },
                RadioStation{ L"us-8", L".977 Country", L"http://26343.live.streamtheworld.com/977_COUNTRY_SC", L"mp3" },
                RadioStation{ L"us-9", L"Big R Radio - 80s Metal FM", L"http://bigrradio.cdnstream1.com/5186_128", L"mp3", L"http://www.bigrradio.com/image/favicon/apple-touch-icon.png" },
                RadioStation{ L"us-10", L"Nostalgie New York", L"http://c32.radioboss.fm:8139/stream", L"mp3", L"https://demigod-assets.sgp1.cdn.digitaloceanspaces.com/landingpages/fatcai/faviconcai.webp" },
                RadioStation{ L"us-11", L"Frisky", L"http://stream2.friskyradio.com/frisky_mp3_hi", L"mp3", L"https://s3.amazonaws.com/media.friskyradio.com/favicon.png" },
                RadioStation{ L"us-12", L"Christmas Vinyl HD", L"https://icecast.walmradio.com:8443/christmas", L"mp3", L"https://icecast.walmradio.com:8443/christmas.png" },
                RadioStation{ L"us-13", L"Hard Rock Heaven", L"http://hydra.cdnstream.com/1521_128", L"mp3", L"https://www.hrhradio.com/wp-content/uploads/2023/08/HRH-BLANCO.png" },
                RadioStation{ L"us-14", L"Miami Beach Radio", L"https://streaming.radiostreamlive.com/miamibeachradio_devices", L"mp3", L"https://cdn-elements.radiostreamlive.com/v1/images/favicon.ico" },
                RadioStation{ L"us-15", L"Frisky Chill", L"http://chill.friskyradio.com/friskychill_mp3_high", L"mp3", L"https://s3.amazonaws.com/media.friskyradio.com/favicon.png" },
                RadioStation{ L"us-16", L"NBC News Radio", L"http://stream.revma.ihrhls.com/zc6043", L"aac", L"https://iscale.iheart.com/catalog/live/6043" },
                RadioStation{ L"us-17", L"Hot 108 JAMZ", L"http://sc.hot108.com:4000/", L"mp3" },
                RadioStation{ L"us-18", L"181.FM - Christmas Classics", L"https://listen.181fm.com/181-xtraditional_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"us-19", L"181.FM - True Blues", L"https://listen.181fm.com/181-blues_128k.mp3", L"mp3", L"http://www.181.fm/favicon.ico" },
                RadioStation{ L"us-20", L"Hip Hop Muzic Hub", L"https://c11.radioboss.fm:8187/stream", L"mp3" },
                RadioStation{ L"us-21", L".977 Oldies", L"http://17573.live.streamtheworld.com/977_OLDIES_SC", L"mp3" },
                RadioStation{ L"us-22", L".977 Hitz", L"http://18853.live.streamtheworld.com/977_HITS_SC", L"mp3" },
                RadioStation{ L"us-23", L"MSNBC", L"https://tunein.cdnstream1.com/3511_96.mp3", L"mp3", L"https://nodeassets.nbcnews.com/cdnassets/projects/ramen/favicon/msnbc/all-other-sizes-PNG.ico/favicon-96x96.png" },
                RadioStation{ L"us-24", L"SMOOTH JAZZ 24/7", L"http://jking.cdnstream1.com/b75154_128mp3", L"mp3" },
                RadioStation{ L"us-25", L"Ambient Sleeping Pill", L"http://radio.stereoscenic.com/asp-h", L"mp3" },
                RadioStation{ L"us-26", L"2000 FM - RnB & Hip-Hop", L"http://bigrradio.cdnstream1.com/5105_128", L"mp3" },
                RadioStation{ L"us-27", L"Radio Paradise Mellow Mix 320k AAC", L"http://stream.radioparadise.com/mellow-320", L"aac", L"https://radioparadise.com/apple-touch-icon.png" },
                RadioStation{ L"us-28", L"St Louis Classic Rock", L"http://74.208.89.18:8000/SLCR_highdef.mp3;", L"mp3", L"http://stlouisclassicrock.com/favicon.ico" },
                RadioStation{ L"us-29", L".977 80s", L"http://17573.live.streamtheworld.com/977_80_SC", L"mp3" },
                RadioStation{ L"us-30", L"Old School Hip Hop - Urbanradio.com", L"http://hydra.cdnstream.com/1540_128", L"mp3" },
            },
        },
        RadioCategory{
            L"de", L"Germany", L"Top stations from Germany",
            {
                RadioStation{ L"de-1", L"SWR3", L"https://liveradio.swr.de/sw282p3/swr3/play.mp3", L"mp3", L"https://swr3.de/assets/swr3/icons/apple-touch-icon.png" },
                RadioStation{ L"de-2", L"80s80s Radio", L"http://regiocast.streamabc.net/regc-80s80smweb2517500-mp3-192-1672667?sABC=6o2s2496%230%23815p2o5642oq6o530n6pqop2582r6rnq%23&aw_0_1st.playerid=&amsparams=playerid:;skey:1798251670", L"mp3", L"https://upload.80s80s.de/production/static/1697296555757/icons/icon_512.ewwAEi8A30w.png" },
                RadioStation{ L"de-3", L"MANGORADIO", L"https://mangoradio.stream.laut.fm/mangoradio", L"mp3", L"https://mangoradio.de/wp-content/uploads/cropped-Logo-192x192.webp" },
                RadioStation{ L"de-4", L"Chillhouse Live", L"https://stream.chillhouse-live.com/live", L"mp3", L"https://chillhouse-live.com/chillhouse-radio-logo.png" },
                RadioStation{ L"de-5", L"Antenne Bayern - Chillout", L"http://mp3channels.webradio.antenne.de/chillout", L"mp3" },
                RadioStation{ L"de-6", L"Bayern 3", L"https://dispatcher.rndfnk.com/br/br3/live/mp3/mid", L"mp3", L"https://api.ardmediathek.de/image-service/images/urn:ard:image:52fd25fc45de7c6a?w=512" },
                RadioStation{ L"de-7", L"90s90s HipHop & Rap", L"http://streams.90s90s.de/hiphop/mp3-192/streams.90s90s.de/", L"mp3" },
                RadioStation{ L"de-8", L"RADIO BOB! Classic Rock", L"http://streams.radiobob.de/bob-classicrock/mp3-192/streams.radiobob.de/", L"mp3" },
                RadioStation{ L"de-9", L"1LIVE", L"https://wdr-1live-live.icecastssl.wdr.de/wdr/1live/live/mp3/128/stream.mp3", L"mp3", L"https://www1.wdr.de/radio/1live/resources/img/favicon/apple-touch-icon.png" },
                RadioStation{ L"de-10", L"Deutschlandfunk | DLF | MP3 128k", L"https://st01.sslstream.dlf.de/dlf/01/128/mp3/stream.mp3?aggregator=web", L"mp3", L"https://www.deutschlandfunk.de/static/img/deutschlandfunk/icons/apple-touch-icon-128x128.png" },
                RadioStation{ L"de-11", L"90s90s Hits", L"http://streams.90s90s.de/pop/mp3-192/streams.90s90s.de/", L"mp3" },
                RadioStation{ L"de-12", L"Antenne Bayern", L"https://stream.antenne.de/antenne/stream/mp3", L"mp3", L"https://i.postimg.cc/TYJQSsJx/1000002936.webp" },
                RadioStation{ L"de-13", L"TranceBase.FM - AAC HD 256k", L"http://listen.trancebase.fm/tunein-aac-hd-pls", L"aac", L"https://www.trancebase.fm/media/icons/trb/apple-touch-icon.png" },
                RadioStation{ L"de-14", L"WDR4", L"https://wdr-wdr4-live.icecastssl.wdr.de/wdr/wdr4/live/mp3/128/stream.mp3", L"mp3", L"https://www1.wdr.de/radio/wdr4/wdrvier_logo104~_v-ARDAustauschformat.jpg" },
                RadioStation{ L"de-15", L"Sunshine Live", L"http://sunsl.streamabc.net/sunsl-sslsimulcast-mp3-192-4434053?sABC=6557p1o3%230%236080533n48sp2nrq0o4389q6o67o3qps%23fgernz.fhafuvar-yvir.qr&aw_0_1st.playerid=stream.sunshine-live.de&amsparams=playerid:stream.sunshine-live.de;skey:1700250035", L"mp3", L"https://upload.wikimedia.org/wikipedia/commons/thumb/0/00/Sunshine_live_Logo_2022.svg/640px-Sunshine_live_Logo_2022.svg.png" },
                RadioStation{ L"de-16", L"NDR 1 Niedersachsen", L"https://icecast.ndr.de/ndr/ndr1niedersachsen/hannover/mp3/128/stream.mp3?1728424471708&aggregator=web", L"mp3", L"https://www.phonostar.de/images/auto_created/NDR1_Niedersachsen2184x184.png" },
                RadioStation{ L"de-17", L"TechnoBase.FM", L"https://listener3.mp3.tb-group.fm/tb.mp3", L"mp3", L"https://cdn.onlineradiobox.com/img/l/0/32040.v12.png" },
                RadioStation{ L"de-18", L"SWR1", L"https://dispatcher.rndfnk.com/swr/swr1/bw/mp3/128/stream.mp3", L"mp3", L"https://www.swr.de/assets/swr/swr1/apple-touch-icon.png" },
                RadioStation{ L"de-19", L"Antenne Bayern - Weihnachtshits", L"http://mp3channels.webradio.antenne.de/weihnachts-hits", L"mp3", L"http://www.antenne.de/logos/station-antenne-bayern/apple-touch-icon.png" },
                RadioStation{ L"de-20", L"Bayern 1 Oberbayern", L"https://dispatcher.rndfnk.com/br/br1/obb/mp3/mid", L"mp3", L"https://api.ardmediathek.de/image-service/images/urn:ard:image:b366004f6196d70c?w=512" },
                RadioStation{ L"de-21", L"Radio Bollerwagen", L"http://player.ffn.de/radiobollerwagen.mp3", L"mp3" },
                RadioStation{ L"de-22", L"Laut.FM 1000 Oldies", L"http://1000oldies.stream.laut.fm/1000oldies?t302=2018-01-16_15-40-29&uuid=37780fea-d865-4439-9a4a-66f3ec1715a0", L"mp3", L"http://1000oldies.de/apple-icon-120x120.png" },
                RadioStation{ L"de-23", L"OLDIE ANTENNE", L"https://s1-webradio.oldie-antenne.de/oldie-antenne?aw_0_1st.playerid=OldieAntenneWebPlayer", L"mp3", L"https://www.oldie-antenne.de/logos/oldie-antenne/apple-touch-icon.png" },
                RadioStation{ L"de-24", L"radio ffn", L"https://player.ffn.de/radioffn.mp3", L"mp3", L"https://www.ffn.de/fileadmin/ffn.de/musik/streams/ffn.png" },
                RadioStation{ L"de-25", L"ROCK ANTENNE Classic Perlen", L"http://mp3channels.webradio.rockantenne.de/classic-perlen", L"mp3", L"http://www.rockantenne.de/logos/station-rock-antenne/apple-touch-icon.png" },
                RadioStation{ L"de-26", L"SWR4 BW [48 aac]", L"https://liveradio.swr.de/sw890cl/swr4bw/", L"mp3", L"https://www.swr.de/assets/swr/swr4/apple-touch-icon-180x180.png" },
                RadioStation{ L"de-27", L"Sunshine Live - Techno", L"http://stream.sunshine-live.de/techno/mp3-192/stream.sunshine-live.de/", L"mp3" },
                RadioStation{ L"de-28", L"Klassik Radio - Klassische Weihnachten", L"https://klassikr.streamabc.net/klr_iy6mpimjwei_n5e7-aac-128-5331326?sABC=6758900q%230%23orq240r0103qo0337onr6o922140oq34%23&zrgnvq=13161515-30nq-42r4-no2p-42n979n7n853&ezfvq=fryrpg-jro&aw_0_1st.playerid=%26metaid%3D13161515-30ad-42e4-ab2c-42a979a7a853%26rmsid%3Dselect-web&amsparams=playerid:%26metaid%3D13161515-30ad-42e4-ab2c-42a979a7a853%26rmsid%3Dselect-web;skey:1733857293", L"aac" },
                RadioStation{ L"de-29", L"Absolut Relax", L"https://edge19.live-sm.absolutradio.de/absolut-relax/stream/aacp", L"aac", L"https://upload.wikimedia.org/wikipedia/commons/thumb/b/b9/Logo_Absolut_relax.svg/960px-Logo_Absolut_relax.svg.png" },
                RadioStation{ L"de-30", L"Klassik Radio - Live", L"https://live.streams.klassikradio.de/klassikradio-deutschland/stream/mp3", L"mp3", L"https://klassikradio.de/img/ms-mediumtile.png" },
            },
        },
        RadioCategory{
            L"nl", L"Netherlands", L"Top stations from Netherlands",
            {
                RadioStation{ L"nl-1", L"NPO Radio 2", L"http://icecast.omroep.nl/radio2-sb-aac", L"aac", L"http://www.nporadio2.nl/apple-touch-icon.png" },
                RadioStation{ L"nl-2", L"Intense Radio - We love Dance 256K", L"https://secure.live-streams.nl/main", L"mp3", L"https://www.intenseradio.net/wp-content/uploads/2023/09/intense-radio-vierkant-4d-2026.jpg" },
                RadioStation{ L"nl-3", L"Christmas Hits Radio NL", L"https://stream06.dotpoint.nl:8006/stream", L"mp3" },
                RadioStation{ L"nl-4", L"Sky Radio Christmas", L"http://playerservices.streamtheworld.com/api/livestream-redirect/SRGSTR08.mp3", L"mp3", L"http://www.skyradio.nl/favicon.ico" },
                RadioStation{ L"nl-5", L"NPO 2", L"http://icecast.omroep.nl/radio2-bb-mp3", L"mp3", L"https://www.nporadio2.nl/svg/npo_radio2_logo.svg" },
                RadioStation{ L"nl-6", L"Radio 538", L"http://playerservices.streamtheworld.com/api/livestream-redirect/RADIO538.mp3", L"mp3", L"https://www.538.nl/favicon.ico" },
                RadioStation{ L"nl-7", L"NPO 3FM", L"https://icecast.omroep.nl/3fm-bb-mp3", L"mp3", L"https://www.npo3fm.nl/apple-touch-icon.png" },
                RadioStation{ L"nl-8", L"NPO Radio 1", L"http://icecast.omroep.nl/radio1-bb-mp3", L"mp3", L"https://www.nporadio1.nl/svg/npo_radio1_logo.svg" },
                RadioStation{ L"nl-9", L"JOE mp3", L"https://icecast-qmusicnl-cdp.triple-it.nl/Joe_nl.mp3", L"mp3", L"https://static.mytuner.mobi/media/tvos_radios/pkhqkus8dmde.jpg" },
                RadioStation{ L"nl-10", L"Radio 10", L"https://playerservices.streamtheworld.com/api/livestream-redirect/RADIO10.mp3?dist=radio10_web&amp;ttag=talpa_consent:0&amp;gdpr=1&amp;gdpr_consent=CPR8CQMPR8CRCADABCNLB7CgAAAAAEJAAAAAAAAMEgKgAVAAuACAAGQARAAmgBPADEAH4AQAAjABXADvAIQARYAjgBOwCsgIpAXmAwQAsJAJAAqACAAGQARAAmABPAHeARwBeY6AWABUAEAAMgAiABMACeAGIAd4BFgCOALzHAAwALgCuAIQUgFgAVABAADIAIgATAAngBiAHeARYAjgC8ygAIAC4BOyQAEAC5KAMAEQAJgAYgB3gEcAXmQgCABMADEAO8AjgYACAK4VADACYARwBeYyAGAEwAjgC8w.YAAAAAAAA4AA", L"mp3", L"https://www.radio10.nl/favicon.ico" },
                RadioStation{ L"nl-11", L"Radio 10 60's & 70's Hits", L"http://28553.live.streamtheworld.com/TLPSTR18_SC", L"mp3", L"https://www.radio10.nl/favicon.ico" },
                RadioStation{ L"nl-12", L"100% NL", L"http://stream.100p.nl/100pctnl.mp3", L"mp3" },
                RadioStation{ L"nl-13", L"Sky Radio", L"https://www.mp3streams.nl/zender/skyradio/stream/8-mp3-128", L"mp3", L"https://www.skyradio.nl/favicon.ico" },
                RadioStation{ L"nl-14", L"Qmusic", L"https://icecast-qmusicnl-cdp.triple-it.nl/Qmusic_nl_live.mp3", L"mp3", L"https://qmusic.nl/assets/qmusic-a1d81a5f88375b3c5507cbc0b064ce1fc8778a076a245bddfd4f2a3e2417c330.png" },
                RadioStation{ L"nl-15", L"NPO Klassiek", L"https://icecast.omroep.nl/radio4-bb-mp3", L"mp3", L"https://www.npoklassiek.nl/svg/npo-klassiek-logo.svg" },
                RadioStation{ L"nl-16", L"NPO Radio 5", L"http://icecast.omroep.nl/radio5-bb-mp3", L"mp3", L"http://www.radio5.nl/apple-touch-icon.png" },
                RadioStation{ L"nl-17", L"Radio Time Out Trance", L"https://s3.slotex.pl/shoutcast/7056/stream", L"mp3" },
                RadioStation{ L"nl-18", L"Sky Radio 90's Hits", L"http://playerservices.streamtheworld.com/api/livestream-redirect/SRGSTR05.mp3", L"mp3", L"http://www.skyradio.nl/favicon.ico" },
                RadioStation{ L"nl-19", L"KINK", L"https://playerservices.streamtheworld.com/api/livestream-redirect/KINK.mp3", L"mp3", L"https://kink.nl/static/apple-touch-icon.png" },
                RadioStation{ L"nl-20", L"RADIO 10 TOP 4000", L"http://playerservices.streamtheworld.com/api/livestream-redirect/TLPSTR24.mp3", L"mp3" },
                RadioStation{ L"nl-21", L"Arrow Classic Rock", L"http://stream.gal.io/arrow", L"mp3", L"https://www.arrow.nl/wp-content/themes/bones-master/library/images/apple-touch-icon.png" },
                RadioStation{ L"nl-22", L"Kerstradio.nl", L"https://mediacp.audiostreamen.nl:8168/stream", L"mp3" },
                RadioStation{ L"nl-23", L"TRANCE 21", L"http://mscp3.live-streams.nl:8020/live.mp3", L"mp3", L"https://trance21.com/img/icon-192.png" },
                RadioStation{ L"nl-24", L"SkyRadio Christmas", L"https://playerservices.streamtheworld.com/api/livestream-redirect/SRGSTR08.mp3", L"mp3" },
                RadioStation{ L"nl-25", L"Sky Radio 80's Hits", L"http://playerservices.streamtheworld.com/api/livestream-redirect/SRGSTR04.mp3", L"mp3", L"http://www.skyradio.nl/favicon.ico" },
                RadioStation{ L"nl-26", L"Hi On Line Lounge Radio", L"http://mediaserv33.live-streams.nl:8036/live", L"mp3" },
                RadioStation{ L"nl-27", L"SLAM!", L"http://stream.slam.nl/slam", L"mp3", L"https://www.slam.nl/favicon.ico" },
                RadioStation{ L"nl-28", L"Radio 10 Disco Classics", L"http://playerservices.streamtheworld.com/api/livestream-redirect/TLPSTR23.mp3", L"mp3", L"https://cdn-profiles.tunein.com/s98495/images/logod.png?t=638756566650000000" },
                RadioStation{ L"nl-29", L"ABBAradio.com", L"https://stream.radio.co/s0489f8245/listen", L"aac", L"https://abbaradio.com/wp-content/uploads/2025/07/ABBAradio.com-Logo-Tr-92x50-1.png" },
                RadioStation{ L"nl-30", L"BNR Nieuwsradio", L"https://stream.bnr.nl/bnr_mp3_128_20", L"mp3", L"https://static.bnr.nl/assets/bnr-next/logo.png" },
            },
        },
        RadioCategory{
            L"ru", L"Russia", L"Top stations from Russia",
            {
                RadioStation{ L"ru-1", L"Anon.FM", L"https://icecast.anon.fm/radio", L"mp3", L"https://icecast.anon.fm/favicon.png" },
                RadioStation{ L"ru-2", L"\u0420\u0435\u0442\u0440\u043e \u0424\u041c", L"http://retroserver.streamr.ru:8043/retro128", L"mp3" },
                RadioStation{ L"ru-3", L"\u0420\u0443\u0441\u0441\u043a\u0438\u0439 \u0420\u043e\u043a - Russian Rock", L"http://rock.volna.top/RusRock", L"aac" },
                RadioStation{ L"ru-4", L"\u0420\u0415\u0422\u0420\u041e \u0425\u0418\u0422 - RETRO HIT", L"http://retro.volna.top/Retro", L"aac" },
                RadioStation{ L"ru-5", L"\u0420\u0430\u0434\u0438\u043e \u00ab\u041a\u043e\u043c\u0441\u043e\u043c\u043e\u043b\u044c\u0441\u043a\u0430\u044f \u041f\u0440\u0430\u0432\u0434\u0430\u00bb | \u041a\u041f \u0420\u043e\u0441\u0441\u0438\u044f", L"http://kpradio.hostingradio.ru:8000/russia.radiokp128.mp3", L"mp3" },
                RadioStation{ L"ru-6", L"\u0415\u0432\u0440\u043e\u043f\u0430 \u043f\u043b\u044e\u0441", L"http://ep128server.streamr.ru:8030/ep128", L"mp3", L"https://radiomap.eu/2015/images/icon-120.png" },
                RadioStation{ L"ru-7", L"\u041a\u043e\u043c\u0441\u043e\u043c\u043e\u043b\u044c\u0441\u043a\u0430\u044f \u043f\u0440\u0430\u0432\u0434\u0430", L"https://kpradio.hostingradio.ru:8000/64", L"mp3", L"https://radiokp.ru/modules/custom/dna_kpradio/modules/kp_favicon/img/favicon-194x194.png?v=1.1" },
                RadioStation{ L"ru-8", L"\u0420\u0430\u0434\u0438\u043e \u041c\u0430\u044f\u043a (Radio Mayak)", L"http://icecast.vgtrk.cdnvideo.ru/mayakfm_mp3_192kbps", L"mp3" },
                RadioStation{ L"ru-9", L"\u0420\u0430\u0434\u0438\u043e \u0428\u0430\u043d\u0441\u043e\u043d - Radio Shanson", L"http://chanson.hostingradio.ru:8041/chanson256.mp3", L"mp3" },
                RadioStation{ L"ru-10", L"\u041d\u0430\u0448\u0435 \u0420\u0430\u0434\u0438\u043e", L"http://nashe.streamr.ru/nashe-128.mp3", L"mp3", L"https://upload.wikimedia.org/wikipedia/commons/7/76/%D0%9D%D0%90%D0%A8%D0%95_%D0%A0%D0%90%D0%94%D0%98%D0%9E.jpg" },
                RadioStation{ L"ru-11", L"\u0434\u043e\u0440\u043e\u0436\u043d\u043e\u0435 \u0440\u0430\u0434\u0438\u043e (Dorognoe Radio)", L"http://dorognoe.hostingradio.ru:8000/dorognoe", L"mp3", L"https://dorognoe.ru/assets/default/i/fav_114x114.png" },
                RadioStation{ L"ru-12", L"\u0420\u0443\u0441\u0441\u043a\u043e\u0435 \u0420\u0430\u0434\u0438\u043e", L"https://rusradio.hostingradio.ru/rusradio96.aacp", L"aac", L"https://cdn.onlineradiobox.com/img/l/8/248.v10.png" },
                RadioStation{ L"ru-13", L"\u043a\u043e\u043c\u0435\u0440\u0441\u0430\u043d\u0442 (Kommersant FM) 93.6 Moscow", L"http://kommersant77.hostingradio.ru:8016/kommersant64.mp3", L"mp3", L"https://im.kommersant.ru/contentflex/images/favicons2020/apple-touch-icon-120.png" },
                RadioStation{ L"ru-14", L"DFM \u0414\u0438\u0441\u043a\u0430\u0447 90-\u0445", L"https://dfm-disc90.hostingradio.ru/disc9096.aacp", L"aac" },
                RadioStation{ L"ru-15", L"\u0420\u0430\u0434\u0438\u043e\u0441\u0442\u0430\u0446\u0438\u044f \u041c\u0430\u044f\u043a \u041c\u043e\u0441\u043a\u0432\u0430 128kbs", L"http://icecast.vgtrk.cdnvideo.ru/mayakfm_mp3_128kbps", L"mp3" },
                RadioStation{ L"ru-16", L"\u0420\u0430\u0434\u0438\u043e \u0420\u0443\u0441\u0441\u043a\u0438\u0435 \u041f\u0435\u0441\u043d\u0438", L"http://listen.rusongs.ru/ru-mp3-128", L"mp3" },
                RadioStation{ L"ru-17", L"\u0428\u0430\u043d\u0441\u043e\u043d \u0420\u0430\u0434\u0438\u043e", L"http://chanson.hostingradio.ru:8041/chanson128.mp3", L"mp3" },
                RadioStation{ L"ru-18", L"\u0432\u0435\u0441\u0442\u0438 \u0444\u043c (Vesti FM)", L"http://icecast.vgtrk.cdnvideo.ru/vestifm_mp3_64kbps", L"mp3" },
                RadioStation{ L"ru-19", L"\u042e\u043c\u043e\u0440 FM", L"http://pub0101.101.ru:8000/stream/air/aac/64/102", L"aac", L"https://www.veseloeradio.ru/design/images/assets/img/icons/touch-icon-ipad.png" },
                RadioStation{ L"ru-20", L"\u0420\u0430\u0434\u0438\u043e \u0420\u0435\u043a\u043e\u0440\u0434 Russian Mix", L"http://radiorecord.hostingradio.ru/rus96.aacp", L"aac", L"http://radiorecord.ru/local/templates/record/assets/build/favicon-set/apple-touch-icon.png" },
                RadioStation{ L"ru-21", L"Instrumental Jazz", L"https://jfm1.hostingradio.ru:14536/ijstream.mp3", L"mp3", L"https://radiojazzfm.ru/favicons/apple-touch-icon.png" },
                RadioStation{ L"ru-22", L"\u041f\u0438\u0442\u0435\u0440 FM - \u0421\u0430\u043d\u043a\u0442-\u041f\u0435\u0442\u0435\u0440\u0431\u0443\u0440\u0433 100.9 \u041c\u0413\u0446", L"http://icecast-piterfm.cdnvideo.ru/piterfm", L"mp3" },
                RadioStation{ L"ru-23", L"Best Deep FM", L"http://myradio24.org/5129_320", L"aac" },
                RadioStation{ L"ru-24", L"Nashe Radio", L"http://nashe1.hostingradio.ru/nashe-128.mp3", L"mp3", L"https://www.nashe.ru/favicons/apple-touch-icon.png" },
                RadioStation{ L"ru-25", L"\u0420\u0430\u0434\u0438\u043e \u0420\u043e\u0441\u0441\u0438\u0438 (Radio Russia)", L"http://icecast.vgtrk.cdnvideo.ru/rrzonam_mp3_128kbps", L"mp3" },
                RadioStation{ L"ru-26", L"\u0417\u0432\u0435\u0437\u0434\u0430", L"https://icecast-zvezda.mediacdn.ru/radio/zvezda/zvezda_128", L"mp3" },
                RadioStation{ L"ru-27", L"\u041d\u043e\u0441\u0442\u0430\u043b\u044c\u0433\u0438\u044f - \u0414\u043e\u0440\u043e\u0436\u043d\u043e\u0435 \u0440\u0430\u0434\u0438\u043e", L"http://stream1.hostingradio.ru:8010/19_mp3_128", L"mp3", L"https://top-radio.ru/assets/image/radio/180/drnostalgy.png" },
                RadioStation{ L"ru-28", L"Mixadance FM", L"https://stream.mixadance.fm/mixadance", L"mp3", L"http://www.mixadance.fm/apple-touch-icon.png" },
                RadioStation{ L"ru-29", L"\u0420\u0430\u0434\u0438\u043e \u041a\u043d\u0438\u0433\u0430", L"http://bookradio.hostingradio.ru:8069/fm", L"mp3", L"https://radiokniga.com/rk.ico" },
                RadioStation{ L"ru-30", L"Comedy radio", L"http://23.105.238.4/gpm-comedyradio495.aacp", L"aac" },
            },
        },
        RadioCategory{
            L"uk", L"England", L"Top stations from England",
            {
                RadioStation{ L"uk-1", L"Radio Caroline", L"http://78.129.202.200:8040/;", L"mp3", L"http://www.radiocaroline.co.uk/favicon.ico" },
                RadioStation{ L"uk-2", L"BBC World Service", L"https://stream.live.vc.bbcmedia.co.uk/bbc_world_service", L"mp3", L"https://rmp.files.bbci.co.uk/rmp-shared-assets/1.4.0/img/network-logos/national/bbc_world_service_colour.svg" },
                RadioStation{ L"uk-3", L"Capital FM London", L"http://media-ice.musicradio.com/CapitalMP3", L"mp3", L"http://assets6.capitalfm.com/2016/11/capital-3d-network-logo-large-canvas-1458228638-herowidev4-0.jpg" },
                RadioStation{ L"uk-4", L"Gold", L"https://media-ssl.musicradio.com/GoldMP3", L"mp3", L"https://www.mygoldmusic.co.uk/assets_v4r/gold/img/favicon-196x196.png" },
                RadioStation{ L"uk-5", L"Heart 80s", L"https://media-ssl.musicradio.com/Heart80sMP3", L"mp3", L"https://www.heart.co.uk/assets_v4r/heart/img/favicon-196x196.png" },
                RadioStation{ L"uk-6", L"Smooth Chill", L"https://media-ssl.musicradio.com/ChillMP3", L"mp3", L"https://www.smoothradio.com/assets_v4r/smooth/img/favicon-196x196.png" },
                RadioStation{ L"uk-7", L"LBC Radio", L"http://media-sov.musicradio.com/LBC973MP3Low", L"mp3", L"http://www.lbc.co.uk/assets_v4r/lbc/img/favicon-196x196.png" },
                RadioStation{ L"uk-8", L"Classic FM", L"http://media-ice.musicradio.com/ClassicFMMP3", L"mp3", L"https://upload.wikimedia.org/wikipedia/commons/thumb/a/ae/Classic_FM_logo.svg/472px-Classic_FM_logo.svg.png" },
                RadioStation{ L"uk-9", L"TMM 1", L"https://listen-msmn.sharp-stream.com/nme1.mp3", L"mp3", L"https://cdn-profiles.tunein.com/s159857/images/logod.png" },
                RadioStation{ L"uk-10", L"Heart London 106.2 [AAC]", L"http://media-ice.musicradio.com/HeartLondon", L"aac", L"http://www.heart.co.uk/assets_v4r/heart/img/favicon-196x196.png" },
                RadioStation{ L"uk-11", L"TMM 2", L"https://listen-msmn.sharp-stream.com/nme2.mp3", L"mp3", L"https://cdn-profiles.tunein.com/s155539/images/logod.png" },
                RadioStation{ L"uk-12", L"Jazz London Radio", L"http://radio.canstream.co.uk:8075/live.mp3", L"mp3", L"https://www.jazzlondonradio.com/images/favicon.ico" },
                RadioStation{ L"uk-13", L"LBC London (National stream)", L"http://media-ice.musicradio.com/LBCUKMP3Low", L"mp3", L"http://lbc.co.uk/assets_v4r/lbc/img/favicon-196x196.png" },
                RadioStation{ L"uk-14", L"Heart Dance", L"https://media-ssl.musicradio.com/HeartDanceMP3", L"mp3", L"https://www.heart.co.uk/assets_v4r/heart/img/favicon-196x196.png" },
                RadioStation{ L"uk-15", L"LBC News", L"https://media-ssl.musicradio.com/LBCNewsUK", L"aac", L"https://herald.musicradio.com/media/02a3caa1-dacf-47b1-ad54-c10728b66cd9.png" },
                RadioStation{ L"uk-16", L"1Mix Radio - Trance (UK) 320kb mp3", L"http://fr2.1mix.co.uk:9000/320b", L"mp3" },
                RadioStation{ L"uk-17", L"CAPITAL - The UK's No.1 Hit Music Station", L"https://media-ssl.musicradio.com/CapitalUK", L"aac", L"https://cdn-profiles.tunein.com/s241396/images/logod.jpg" },
                RadioStation{ L"uk-18", L"Classic FM HD", L"https://ice-sov.musicradio.com/ClassicFMHD?hdauth=:2000000000:a290d4b39a16153061d4c743008b9fe8d424a7e5ec6469d40acf51fdcd336e80", L"aac", L"https://is1-ssl.mzstatic.com/image/thumb/Purple116/v4/bd/a7/bf/bda7bf4f-16e9-6b60-0d87-a39d432b505e/AppIcon-1x_U007emarketing-0-7-0-85-220.png/492x0w.webp" },
                RadioStation{ L"uk-19", L"Heart UK", L"http://media-ice.musicradio.com/HeartUKMP3", L"mp3" },
                RadioStation{ L"uk-20", L"HearMe - Classic Hard Rock", L"https://radio.hearme.fm:8250/stream", L"mp3" },
                RadioStation{ L"uk-21", L"Smooth Christmas", L"https://media-ice.musicradio.com/SmoothXmasMP3", L"mp3" },
                RadioStation{ L"uk-22", L"Heart 90s", L"https://media-ssl.musicradio.com/Heart90sMP3", L"mp3", L"https://www.heart.co.uk/assets_v4r/heart/img/favicon-196x196.png" },
                RadioStation{ L"uk-23", L"Smooth Radio (London, UK) 48k aac+", L"http://media-the.musicradio.com/SmoothLondon", L"aac", L"https://www.smoothradio.com/assets_v4r/smooth/img/favicon-196x196.png" },
                RadioStation{ L"uk-24", L"BBC Arabic", L"https://stream.live.vc.bbcmedia.co.uk/bbc_arabic_radio", L"mp3" },
                RadioStation{ L"uk-25", L"talkSPORT", L"https://radio.talksport.com/stream", L"aac", L"https://encrypted-tbn0.gstatic.com/images?q=tbn:ANd9GcRAcdmwRcs4FcWk_OQqxq4EyZH5YA7ixM2dvQ&usqp=CAU" },
                RadioStation{ L"uk-26", L"1Mix Radio - Trance #1 (UK) 320kb mp3", L"http://fr2.1mix.co.uk:9000/320", L"mp3" },
                RadioStation{ L"uk-27", L"JFSR - Jazz Funk Soul Radio", L"https://s2.radio.co/s22ae5a8a6/listen", L"aac", L"https://jfsr.co.uk/wp-content/uploads/2020/08/cropped-JFSR-Favicon-300x300.png" },
                RadioStation{ L"uk-28", L"Dance UK Radio danceradiouk", L"http://51.89.148.171:8022/stream", L"mp3", L"https://www.danceradiouk.com/wp-content/uploads/2021/02/druk300-150x150.png" },
                RadioStation{ L"uk-29", L"Classic FM Christmas", L"https://media-ssl.musicradio.com/ClassicFMXmasMP3", L"mp3", L"https://www.globalplayer.com/assets/track-placeholders/classicfmchristmas.png" },
                RadioStation{ L"uk-30", L"Pink Floyd", L"https://stream.pcradio.ru/Pink_Floyd-hi", L"aac" },
            },
        },
    };
    return catalog;
}

} // namespace

const std::vector<RadioCategory>& radio_catalog()
{
    return build_catalog();
}

RadioCatalogSidebarOrder radio_catalog_sidebar_order()
{
    static const wchar_t* const kCountryFirst[] = { L"ar", L"us", L"de", L"nl", L"ru", L"uk" };
    const std::vector<RadioCategory>& catalog = radio_catalog();
    RadioCatalogSidebarOrder out;
    out.indices.reserve(catalog.size());
    for (const wchar_t* cid : kCountryFirst) {
        for (size_t i = 0; i < catalog.size(); ++i) {
            if (catalog[i].id == cid) {
                out.indices.push_back(i);
                ++out.country_count;
            }
        }
    }
    for (size_t i = 0; i < catalog.size(); ++i) {
        bool is_country = false;
        for (const wchar_t* cid : kCountryFirst) {
            if (catalog[i].id == cid) {
                is_country = true;
                break;
            }
        }
        if (!is_country)
            out.indices.push_back(i);
    }
    return out;
}
