# ROS2 equivalent of the AIS MachineVariant SCS channel (SCLBlkSig<std::string> fields flattened).
# Status values follow SCLBlkSig: 0 = valid (SCL_BLK_SIG_STATUS_VALID), anything else is not valid.

string machine_variant
uint8 machine_variant_status
string machine_options
uint8 machine_options_status
