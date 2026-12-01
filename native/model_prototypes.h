void boa_model_reset(void);
undefined4 boa_model_allocate(int param_1);
void boa_singleton_weights(int param_1,int param_2,uint *param_3,int *param_4);
int boa_escape_weight(int param_1);
undefined4 boa_context_decode(int param_1,uint *param_2);
void boa_release_symbols(int param_1);
void boa_evict_context(int *param_1);
int * boa_context_find_or_create(int param_1,uint param_2,uint param_3,int param_4);
void boa_add_symbol(int param_1,uint param_2,undefined4 param_3);
void boa_increment_symbol(int param_1,int param_2);
void boa_update_escape_tables(int param_1,int param_2,int param_3);
void boa_match_search(void);
int boa_model_update(int param_1,int param_2,uint param_3);
void boa_prepare_contexts(int param_1);
void boa_solid_rescale(void);
int boa_decode_symbol(int param_1,uint *param_2);
void boa_decode_stream(undefined4 param_1,undefined4 param_2,int param_3,int param_4,undefined4 param_5,
                 undefined4 param_6,code *param_7);
void boa_crc_init(void);
undefined4 boa_crc_start(void);
uint boa_crc_finish(uint param_1);
uint boa_crc_update(uint param_1,byte *param_2,int param_3);
void boa_length_init(int param_1);
int boa_length_decode(int *param_1);
int boa_log_index(int param_1);
undefined4
boa_inverse_transform_write(undefined4 param_1,undefined4 param_2,uint param_3,int param_4,int param_5,int param_6);
