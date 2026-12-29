idf_component_register(
  INCLUDE_DIRS "include"
  SRC_DIRS "src"
  EMBED_TXTFILES "cores.csv"
  REQUIRES format emu-sdk
  PRIV_REQUIRES box-emu)
