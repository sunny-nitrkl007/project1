# ROS2 equivalent of the AIS MachineSN SCS channel (SCLBlkSig<std::string> fields flattened).
# Status values follow SCLBlkSig: 0 = valid (SCL_BLK_SIG_STATUS_VALID), anything else is not valid.

string machine_sn
uint8 machine_sn_status
string equipment_id
uint8 equipment_id_status
