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
                RadioStation{ L"80s-1", L"80s 80s Main", L"https://regiocast.streamabc.net/regc-80s80smweb2517500-mp3-192-1672667", L"mp3" },
                RadioStation{ L"80s-2", L"Rhythm 80s HQ", L"https://stream.mybroadbandradio.com/80srhythmhq", L"mp3" },
                RadioStation{ L"80s-3", L"My Radio 80s", L"https://s22.myradiostream.com/:7728/listen.mp3", L"mp3" },
                RadioStation{ L"80s-4", L"80s Event", L"https://regiocast.streamabc.net/regc-80s80sevent026349418-mp3-192-6884259", L"mp3" },
                RadioStation{ L"80s-5", L"80s Dance Mix", L"https://regiocast.streamabc.net/regc-80s80sdm4383853-mp3-192-4947593", L"mp3" },
                RadioStation{ L"80s-6", L"80s Deutsch", L"https://regiocast.streamabc.net/regc-80s80sdeutsch9246502-mp3-192-4601709", L"mp3" },
                RadioStation{ L"80s-7", L"80s Soul", L"https://regiocast.streamabc.net/regc-80s80ssoul8277002-mp3-192-1187403", L"mp3" },
                RadioStation{ L"80s-8", L"80s Hip Hop", L"https://regiocast.streamabc.net/regc-80s80shiphop3449572-mp3-192-3635250", L"mp3" },
                RadioStation{ L"80s-9", L"80s Italo Hits", L"https://regiocast.streamabc.net/regc-80s80sitalohits4327678-mp3-192-4934150", L"mp3" },
                RadioStation{ L"80s-10", L"80s Rock", L"https://regiocast.streamabc.net/regc-80s80srock2191507-mp3-192-4255750", L"mp3" },
                RadioStation{ L"80s-12", L"80s Forever", L"https://s2.ssl-stream.com/listen/80s_forever/256.mp3", L"mp3" },
                RadioStation{ L"80s-13", L"80s Mix Radio", L"https://80s-mix-radio.stream.laut.fm/80s-mix-radio", L"mp3" },
            },
        },
        RadioCategory{
            L"90s", L"90s", L"Nostalgia & throwback hits",
            {
                RadioStation{ L"90s-1", L"Heart 90s", L"https://ice-sov.musicradio.com/Heart90sMP3", L"mp3" },
                RadioStation{ L"90s-2", L"90s 90s Pop", L"https://regiocast.streamabc.net/regc-90s90spop4760822-mp3-128-3241396", L"mp3" },
                RadioStation{ L"90s-3", L"Nostalgie 90er", L"https://edge15.streamonkey.net/nostalgie-90er/stream/mp3", L"mp3" },
                RadioStation{ L"90s-7", L"ARN iHeart 10", L"https://28893.live.streamtheworld.com/ARN_IHRT10.mp3", L"mp3" },
            },
        },
        RadioCategory{
            L"test-iheart", L"Solo iHeart", L"Música 24/7 de iHeartRadio",
            {
                RadioStation{ L"test-ih-1", L"Z100 New York", L"https://stream.revma.ihrhls.com/zc1469", L"aac" },
                RadioStation{ L"test-ih-10", L"Smells Like the 90s", L"https://stream.revma.ihrhls.com/zc6437", L"aac" },
                RadioStation{ L"test-ih-11", L"Alt Rewind", L"https://stream.revma.ihrhls.com/zc6950", L"aac" },
                RadioStation{ L"test-ih-16", L"Beatles Now And Then", L"https://stream.revma.ihrhls.com/zc10023", L"aac" },
                RadioStation{ L"test-ih-19", L"Broadway", L"https://stream.revma.ihrhls.com/zc7378", L"aac" },
                RadioStation{ L"test-ih-21", L"90s Dance by Mix", L"https://playerservices.streamtheworld.com/api/livestream-redirect/ACIR11_s01AAC.aac", L"aacp" },
                RadioStation{ L"test-ih-22", L"Amor Solo Pop", L"https://playerservices.streamtheworld.com/api/livestream-redirect/ACIR03_s01AAC.aac", L"aacp" },
            },
        },
        RadioCategory{
            L"test-181", L"Solo 181.fm", L"Música 24/7 de 181.FM",
            {
                RadioStation{ L"test-181-1", L"181 The Beat HipHop", L"https://listen.181fm.com/181-beat_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-2", L"181 Highway Rock", L"https://listen.181fm.com/181-highway_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-3", L"181 80s HairBand", L"https://listen.181fm.com/181-hairband_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-4", L"181 The Buzz Alt Rock", L"https://listen.181fm.com/181-buzz_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-5", L"181 Rock 40", L"https://listen.181fm.com/181-rock40_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-6", L"181 Classic Buzz Alt", L"https://listen.181fm.com/181-classicbuzz_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-7", L"181 Techno Club", L"https://listen.181fm.com/181-technoclub_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-8", L"181 Party", L"https://listen.181fm.com/181-party_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-9", L"181 The Box Urban", L"https://listen.181fm.com/181-thebox_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-10", L"181 True RnB", L"https://listen.181fm.com/181-rnb_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-11", L"181 Mellow Gold", L"https://listen.181fm.com/181-mellow_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-12", L"181 Chilled Out", L"https://listen.181fm.com/181-chilled_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-13", L"181 Super 70s", L"https://listen.181fm.com/181-70s_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-14", L"181 90s Country", L"https://listen.181fm.com/181-90scountry_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-15", L"181 Old School HipHop", L"http://listen.181fm.com/181-oldschool_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-16", L"181 Awesome 80s", L"http://listen.181fm.com/181-awesome80s_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-17", L"181 HardRock", L"http://listen.181fm.com/181-hardrock_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-18", L"181 90s Alternative", L"http://listen.181fm.com/181-90salt_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-19", L"181 Eagle Classic", L"http://listen.181fm.com/181-eagle_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-20", L"181 Power Top 40", L"http://listen.181fm.com/181-power_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-21", L"181 90s Dance", L"http://listen.181fm.com/181-90sdance_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-22", L"181 Star 90s", L"http://listen.181fm.com/181-star90s_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-23", L"181 Lite 80s", L"http://listen.181fm.com/181-lite80s_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-24", L"181 Lite 90s", L"http://listen.181fm.com/181-lite90s_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-25", L"181 Rock 181", L"http://listen.181fm.com/181-rock_128k.mp3", L"mp3" },
                RadioStation{ L"test-181-26", L"181 Energy 93 Euro EDM", L"http://listen.181fm.com/181-energy93_128k.mp3", L"mp3" },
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
                RadioStation{ L"jazz-1", L"Jazz FM", L"https://jazz.stream.laut.fm/jazz", L"mp3" },
                RadioStation{ L"jazz-2", L"Teploe Jazz", L"https://listen.teploe.net:8001/jazz", L"mp3" },
                RadioStation{ L"jazz-3", L"Jazz FM 91", L"https://jazzfm91.streamb.live/SB00024", L"mp3" },
                RadioStation{ L"jazz-4", L"KSDS Jazz", L"https://ksds-ice.streamguys1.com/ksds.mp3", L"mp3" },
                RadioStation{ L"jazz-5", L"Jazz Radio Co", L"https://streaming.radio.co/s774887f7b/listen", L"mp3" },
                RadioStation{ L"jazz-6", L"KWMU Jazz", L"https://kwmu2-ice.streamguys1.com/jazz-128", L"mp3" },
                RadioStation{ L"jazz-7", L"Musorok Jazzy", L"https://radio.musorok.org/listen/jazzy/jazzy.mp3", L"mp3" },
            },
        },
        RadioCategory{
            L"jungle", L"Jungle", L"Fast breakbeats & dark bass",
            {
                RadioStation{ L"jng-1", L"Future Drum Radio", L"https://futuredr.radioca.st/stream?type=http&nocache=3338", L"mp3" },
                RadioStation{ L"jng-3", L"Zeno Jungle", L"https://stream.zeno.fm/c15bu3wqgy8uv", L"mp3" },
                RadioStation{ L"jng-4", L"Jungle Stream", L"http://213.141.131.10:8000/jungle", L"mp3" },
            },
        },
        RadioCategory{
            L"linkin-park", L"Linkin Park", L"Hybrid Theory to Living Things",
            {
                RadioStation{ L"lp-1", L"NRJ Linkin Park", L"https://streaming.nrjaudio.fm/ouvfbfoarp52", L"mp3" },
                RadioStation{ L"lp-2", L"Rus Radio LP", L"https://rusradio.hostingradio.ru/linkinpark96.aacp", L"aacp" },
            },
        },
        RadioCategory{
            L"liquid", L"Liquid", L"Smooth liquid funk vibes",
            {
                RadioStation{ L"liq-2", L"Record Liquid Funk", L"https://online.radiorecord.com.ua/liquidfunk", L"mp3" },
                RadioStation{ L"liq-3", L"101.ru Liquid Funk", L"https://srv01.gpmradio.ru/stream/pro/aac/64/272", L"aac" },
                RadioStation{ L"liq-4", L"Zeno Liquid DnB", L"https://stream.zeno.fm/ug59eq099yzuv", L"mp3" },
                RadioStation{ L"liq-10", L"Record Neurofunk", L"https://radiorecord.hostingradio.ru/neurofunk96.aacp", L"aacp" },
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
                RadioStation{ L"nm-2", L"Hotmix Metal", L"https://streaming.hotmixradio.fr/hotmix-metal-en-mp3", L"mp3" },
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
    };
    return catalog;
}

} // namespace

const std::vector<RadioCategory>& radio_catalog()
{
    return build_catalog();
}
