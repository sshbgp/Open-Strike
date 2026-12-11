# Weapon PDF Research

This is the evidence log for matching the game weapon roster to real-world
variants. Use PDFs for dimensions, component layout, and model-specific
configuration; photographs are only silhouette/appearance references. A source
being listed here does not mean its dimensions or every external detail have
been fully extracted. The table calls out what remains to be verified.

Only external modeling facts are recorded here. Operational procedures in
operator and maintenance manuals are out of scope.

## Extracted PDF dimensions

| Asset | PDF evidence | Extracted dimensions |
|---|---|---|
| `aug` | [STEYR AUG A3 product sheet](https://www.steyrmannlicher.ro/pdf/STM_Produktblatt_AUG_A3_press_01.pdf), p. 1 | AUG A3: 745 mm overall with 455 mm barrel. Confirm the exact in-game A3/SF configuration before applying this value. |
| `fiveseven` | [FN Five-seveN Mk2 technical data](https://fnherstal.com/app/uploads/technical-data-fiveseven_0.pdf), p. 1 | 208 mm overall; 122 mm barrel. |
| `galil` | [Small Arms Survey, Galil and close derivatives](https://www.smallarmssurvey.org/sites/default/files/SAS_weapons-assault-rifles-Galil.pdf), p. 1 | Galil AR/ARM in 5.56 mm: 987 mm stock extended / 742 mm folded. This replaces the previous Galil ACE proxy. |
| `m4a1s`, `rifle` | [US Army TM 9-1005-319-10](../assets_src/references/TM9-1005-319-10_PD-USArmy.pdf) | M4/M4A1: 33.0 in extended / 29.75 in collapsed, as recorded from the manual's specifications. |
| `mp7` | [HK MP7 performance sheet](https://hk-usa.com/wp-content/uploads/2025/08/904203-Performance-Sheet-MP7-EN.pdf), dimensions table | MP7A1/A2: 640 mm maximum / 420 mm minimum; 180 mm barrel. |
| `negev` | [IWI Negev technical brochure](https://iwi.net/wp-content/uploads/2021/03/IWI_negev_brochure_2021_EN.pdf), p. 1 | 5.56 mm Negev: 1,020 mm extended / 810 mm folded; 460 mm barrel. |
| `p90` | [FN P90 technical data](https://fnherstal.com/app/uploads/Technical-Data_fnp90.pdf), p. 1 | Standard and Tactical: 505 mm overall; 264 mm barrel. |
| `ssg08` | [STEYR SSG 08 product sheet](https://www.steyrmannlicher.ro/pdf/STM_Produktblatt_SSG_08_press_01.pdf), p. 1 | 1,182 mm with 600 mm barrel, or 1,090 mm with 508 mm barrel; folded-stock lengths are 960 mm and 868 mm respectively. Choose the exact barrel configuration before changing the trace. |
| `ak47` | [1968 AKM technical drawings](../assets_src/references/ak47/AKM_technical_drawings_1968_RU.pdf) | Scanned dimensioned drawings are present locally; searchable text is unavailable, so individual dimensions still need page-level inspection. |
| `lmg` | [FN M249S PARA sell sheet](https://fnamerica.wpenginepowered.com/wp-content/uploads/2025/02/2501_FNM249SPARA_SellSheet_WEB.pdf), p. 1 | This is the civilian M249S PARA, not the military M249. It lists a 16.1 in barrel and 31.5-37 in overall length; do not treat these as the military configuration's definitive dimensions. |

## Roster source matrix

| Game asset | PDF located | Status / next verification |
|---|---|---|
| `ak47` | [AKM technical drawings](../assets_src/references/ak47/AKM_technical_drawings_1968_RU.pdf) | Correct family; inspect dimensioned pages directly because the scan has no searchable text. |
| `aug` | [AUG A3 sheet](https://www.steyrmannlicher.ro/pdf/STM_Produktblatt_AUG_A3_press_01.pdf) | Dimensions extracted above. Confirm whether the game silhouette matches A3 or A3 SF before using the sheet's 745 mm length. |
| `awp` | [Accuracy International AW Sniper manual](http://www.indaginibalistiche.it/utlities/manuali/accuracy_international_aw_sniper_EN.pdf) | Manual located for the AW family; verify the exact AWM/G22 barrel and stock configuration against its dimensional pages. |
| `bizon` | [PP-19 Bizon manual listing](https://www.scribd.com/document/1012772960/PP-19-Bizon-SMG-inRussian) | User-uploaded Russian scan only surfaced in search. Not yet verified as an authoritative or dimensioned source. |
| `cz75` | [CZ 75 instruction manual](https://archive.org/download/lots-of-gun-pdfs-firearms-manuals/Gun%20PDFs/cz_75.pdf) | Manual located; extract the correct CZ 75 B variant's dimensions and external part references. |
| `deagle` | [Desert Eagle pistols manual](https://www.armas.es/files/page/mod_ficheros/1/0060-desert_eagle.pdf) | PDF covers Mark I/VII/XIX; confirm the in-game Mark and barrel configuration. |
| `dual_berettas` | [US Army M9 technical manual](https://www.biggerhammer.net/manuals/m9/M9B.PDF) | Relevant to the Beretta 92/M9 family; the asset is two pistols, so duplicate only after validating the exact base model. |
| `famas` | [FAMAS F1 manual](https://www.forgottenweapons.com/wp-content/uploads/manuals/FAMAS%20F1%20manual%20English.pdf) | F1-specific PDF located; exact dimensions and page references still need extraction. |
| `fiveseven` | [FN Five-seveN Mk2 sheet](https://fnherstal.com/app/uploads/technical-data-fiveseven_0.pdf) | Manufacturer dimensions extracted above. Match the Mk2 appearance before applying details to the current trace. |
| `g3sg1` | [HK G3 SG/1 sniper-rifle reference](https://hk-manuals.s3.amazonaws.com/files/Misc/Optics/Sniper_Rifles_G3_SG1_and_HK_33_SG1.pdf) | Variant-specific PDF located; verify dimensions and visible fittings. |
| `galil` | [Small Arms Survey Galil reference](https://www.smallarmssurvey.org/sites/default/files/SAS_weapons-assault-rifles-Galil.pdf) | AR/ARM dimensions extracted above; the trace has been changed from ACE to Galil AR. |
| `glock17` | [GLOCK Safe Action Pistols manual](https://www.glockspiel.com/oam/glock-manuals/glock-gen5-2017.pdf) | Gen5 manual located via a secondary host; verify dimensions and sight/slide configuration from a primary GLOCK source if available. |
| `m4a1s` | [US Army M4/M4A1 manual](../assets_src/references/TM9-1005-319-10_PD-USArmy.pdf) | Dimensions extracted above. Suppressor dimensions need a separate manufacturer PDF before final assembled-length sign-off. |
| `mac10` | [Ingram MAC-10/MAC-11 manual](https://archive.org/download/firearms-ingram-mac-10--mac-11-submachine-gun/ingrammac-10mac-11submachinegun_text.pdf) | Manual located; extract the MAC-10 stock configuration and dimension table. |
| `mag7` | No suitable technical PDF located | Manufacturer dimensions are currently cited in the trace notes only; do not call the model dimension-verified until a product sheet or technical drawing is found. |
| `mp5sd` | [HK MP5 family reference](https://www.smallarmssurvey.org/sites/default/files/SAS-weapons-sub-machine-guns-Heckler-Koch-MP5.pdf) and [HK MP5 manual](https://hk-usa.com/wp-content/uploads/2023/09/MP5-22-Manual.pdf) | Family references located, but the manual is not an MP5SD-specific technical sheet. Verify SD barrel/suppressor and stock dimensions separately. |
| `mp7` | [HK MP7 performance sheet](https://hk-usa.com/wp-content/uploads/2025/08/904203-Performance-Sheet-MP7-EN.pdf) | Manufacturer dimensions extracted above. |
| `negev` | [IWI Negev brochure](https://iwi.net/wp-content/uploads/2021/03/IWI_negev_brochure_2021_EN.pdf) | Manufacturer dimensions extracted above; confirm which stock/barrel configuration the game trace represents. |
| `p90` | [FN P90 technical data](https://fnherstal.com/app/uploads/Technical-Data_fnp90.pdf) | Manufacturer dimensions extracted above. |
| `p2000` | [HK P2000/P2000SK manual](https://s3.amazonaws.com/hk-manuals/files/Pistol/P2000/P2000_Series_Operators_Manual.pdf) | PDF located; use P2000 rather than P2000SK dimensions and verify the slide/frame variant. |
| `p250` | [SIG Sauer P250 owner's manual](https://www.sigsauer.com/media/sigsauer/resources/17SIG2388_P250OwnersManual_8501487-01REV02_proof.pdf) | PDF located; select the game's compact/full-size configuration before extracting dimensions. |
| `r8` | No suitable real-firearm PDF located | The game R8 is fictional. A 327 TRR8 airgun manual is not valid evidence for a real revolver; choose and document a real proxy before final modeling. |
| `rifle` | [US Army M4/M4A1 manual](../assets_src/references/TM9-1005-319-10_PD-USArmy.pdf) | Dimension reference applies to the M4 platform. The current trace notes call it M4A4, a fictional designation; keep that distinction explicit. |
| `sawedoff` | [Stoeger Coach Gun manual](https://stoegerindustries.com/sites/default/files/content/media/manuals/2021-12/coach_gun_single_trigger_ext_model_and_double_defens_stoeger.pdf) | Side-by-side family PDF located, but it does not establish a unique real-world cut-down model. The current pump-action trace is not a suitable proxy. |
| `scar20` | [FN SCAR 20S manual](https://tiradoresprecision.com/wp-content/uploads/2020/04/1711_FN_SCAR_20S_OM_final-1.pdf) | 20S manual located; verify barrel, stock, and optic configuration rather than using a general SCAR-H image. |
| `sg553` | [SG 553 manual](https://renehild-tactical.ch/wp-content/uploads/2019/07/SIG-SG553-Bedienungsanleitung.pdf) | Variant manual located, but no usable dimensional table has been extracted. The current trace is scaled from a full-length Stgw 90/SG 550 image and must be replaced or re-traced. |
| `ssg08` | [STEYR SSG 08 sheet](https://www.steyrmannlicher.ro/pdf/STM_Produktblatt_SSG_08_press_01.pdf) | Manufacturer dimensions extracted above; pick the 508 mm or 600 mm barrel configuration. |
| `tec9` | [Intratec TEC-DC9 manual](https://ia800908.us.archive.org/4/items/Intratec_Tec_Dc9/Intratec_Tec_Dc9_text.pdf) | Model-specific PDF located; extract the correct DC9 configuration and dimensions. |
| `ump45` | [HK UMP armorer's manual](https://hk-manuals.s3.amazonaws.com/files/Armorer/UMP_USC/UMP_Armorers_Manual.pdf) and [UMP operator manual](https://www.armas.es/files/page/mod_ficheros/1/0058-subfusil_ump_45_ump_40.pdf) | UMP family PDFs located; verify .45 magazine, barrel, and stock configuration. |
| `usp_s` | [HK USP operator manual](https://hk-usa.com/wp-content/uploads/2023/09/USP-Operators-Manual-3_1_21-1.pdf) | Family manual located; find a USP Tactical/suppressor technical sheet before setting assembled length. |
| `xm1014` | [Benelli M4-A1 manual](https://www.benellidefense.com/wp-content/uploads/2024/10/M4-A1-use-maintenance-manual.pdf) and [USMC M1014 manual](https://rxarms.com/wp-content/uploads/2023/11/Benelli-M1014-USMC-Manual.pdf) | Correct family PDFs located. The current trace cites a Remington 870 photo and needs a Benelli M1014 silhouette/configuration check. |
| `shotgun` | [US Army Mossberg 500/590 technical manual](https://archive.org/download/16-manuali-duso-e-manutenzione-per-armi-specifiche-use-and-maintenance-manuals-f_20230430/ARMY%20TM%209-1005-338-13%26P%20Technical%20Manual%20for%20Mossberg%2012-Gauge%20Shotgun%20Model%20500%2C%20590%20-%20May%202005.pdf) | Procedural shotgun is a 590A1-style proxy; locate the 590A1-specific product sheet and confirm its configured barrel/stock length. |
| `smg` | [Ingram MAC-10/MAC-11 manual](https://archive.org/download/firearms-ingram-mac-10--mac-11-submachine-gun/ingrammac-10mac-11submachinegun_text.pdf) | Procedural SMG proxy is MAC-10-style; extract dimensions for the selected stock configuration. |
| `lmg` | [US Army M249 manual](http://ugcsurvival.com/weaponsmanuals/FM%2023-14%2019940126%20M249%20Light%20Machine%20Gun.pdf) and [FN M249S PARA sheet](https://fnamerica.wpenginepowered.com/wp-content/uploads/2025/02/2501_FNM249SPARA_SellSheet_WEB.pdf) | Prefer the military M249 manual for the procedural model; the manufacturer sheet is for the civilian M249S PARA. |
| `m9_bayonet` | [M9 bayonet TM 9-1005-237-23&P](https://m9bayonet.com/library/TM9-1005-237-23P.pdf) | Technical manual located; extracted text identifies blade length only. Overall-length evidence still needs page inspection. |
| `butterfly` | No suitable model-specific technical PDF located | "Butterfly knife" identifies a mechanism/type, not one exact model. Pick a documented real-world proxy and its technical drawing before final dimensions. |
| `zeus` | [TASER X26E technical data sheet](https://www.yadkinville.org/sites/default/files/uploads/police/staff-resources/taser-x26e-001_j.pdf) | PDF located as an exterior-form proxy. Extract only case dimensions/visible components relevant to modeling. |

## Highest-priority trace corrections

1. `sg553`: replace the Stgw 90/SG 550 trace image and use an SG 553 configuration.
2. `xm1014`: replace the Remington 870 reference with Benelli M1014 evidence.
3. `sawedoff`: replace the single-barrel pump proxy with a side-by-side form; treat the game silhouette as fictional unless a specific real model is selected.
4. `usp_s`: measure the assembled suppressed configuration using a compatible USP Tactical and suppressor PDF.
5. `r8`, `mag7`, and `butterfly`: obtain stronger source PDFs or record that the game asset is a fictional/type-level approximation.

The Galil AR trace has already been updated against the 987 mm extended length in
the cited PDF. The matrix is not final visual sign-off; each corrected trace
still requires the Blender overlay and in-game inspection gates in
[weapon-std.md](weapon-std.md).
