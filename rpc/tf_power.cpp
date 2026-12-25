// power votes and VTCM acquisition (DSP side).
#include "tf_common.h"

// The corner index of tf_power's mode argument (tf_common.h).
static HAP_dcvs_voltage_corner_t corner_of(int i) {
  switch (i) {
    case 1: return HAP_DCVS_VCORNER_TURBO;
    case 2: return HAP_DCVS_VCORNER_NOM_PLUS;
    case 3: return HAP_DCVS_VCORNER_NOM;
    default: return HAP_DCVS_VCORNER_MAX;
  }
}

extern "C" int tf_power(void* ctx, int mode_bits, int64_t* rc_out) {
  HAP_power_request_t r;
  int rc_hvx = 0, rc_dcvs = 0;
  const int mode = mode_bits & 15;
  const HAP_dcvs_voltage_corner_t corner = corner_of((mode_bits >> 4) & 15);
  if (mode == 0) {
    // Drop the vote: DCVS back on, no corner floor, sleep allowed.
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_DCVS_v3;
    r.dcvs_v3.set_dcvs_enable = TRUE;
    r.dcvs_v3.dcvs_enable = TRUE;
    r.dcvs_v3.dcvs_option = HAP_DCVS_V2_POWER_SAVER_MODE;
    r.dcvs_v3.set_core_params = TRUE;
    r.dcvs_v3.core_params.min_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.core_params.max_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.core_params.target_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.set_bus_params = TRUE;
    r.dcvs_v3.bus_params.min_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.bus_params.max_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.bus_params.target_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.set_sleep_disable = TRUE;
    r.dcvs_v3.sleep_disable = FALSE;
    rc_dcvs = HAP_power_set(ctx, &r);
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_HVX;
    r.hvx.power_up = FALSE;
    rc_hvx = HAP_power_set(ctx, &r);
  } else {
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_HVX;
    r.hvx.power_up = TRUE;
    rc_hvx = HAP_power_set(ctx, &r);
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_DCVS_v3;
    r.dcvs_v3.set_dcvs_enable = TRUE;
    r.dcvs_v3.dcvs_enable = mode == 2 ? TRUE : FALSE;
    r.dcvs_v3.dcvs_option = HAP_DCVS_V2_PERFORMANCE_MODE;
    r.dcvs_v3.set_core_params = TRUE;
    r.dcvs_v3.core_params.min_corner = corner;
    r.dcvs_v3.core_params.max_corner = corner;
    r.dcvs_v3.core_params.target_corner = corner;
    r.dcvs_v3.set_bus_params = TRUE;
    r.dcvs_v3.bus_params.min_corner = corner;
    r.dcvs_v3.bus_params.max_corner = corner;
    r.dcvs_v3.bus_params.target_corner = corner;
    r.dcvs_v3.set_sleep_disable = TRUE;
    r.dcvs_v3.sleep_disable = TRUE;
    r.dcvs_v3.set_latency = TRUE;
    r.dcvs_v3.latency = 40;
    rc_dcvs = HAP_power_set(ctx, &r);
  }
  if (rc_out) { rc_out[0] = rc_hvx; rc_out[1] = rc_dcvs; }
  return rc_hvx ? rc_hvx : rc_dcvs;
}

extern "C" int tf_vtcm_acquire(tf_vtcm* v, unsigned int size, unsigned int timeout_us) {
  if (v->ctx) return TF_ERR_STATE;
  compute_res_attr_t a;
  const uint64_t t0 = tf_ticks();
  if (HAP_compute_res_attr_init(&a) != 0) return TF_ERR_VTCM;
  if (HAP_compute_res_attr_set_vtcm_param(&a, size, 1) != 0) return TF_ERR_VTCM;
  unsigned int ctx = HAP_compute_res_acquire(&a, timeout_us);
  const uint64_t t1 = tf_ticks();
  v->acquire_ticks = t1 - t0;
  if (!ctx) return TF_ERR_VTCM;
  v->ctx = ctx;
  v->ptr = HAP_compute_res_attr_get_vtcm_ptr(&a);
  v->size = size;
  if (!v->ptr) { HAP_compute_res_release(ctx); v->ctx = 0; return TF_ERR_VTCM; }
  return 0;
}

extern "C" int tf_vtcm_release(tf_vtcm* v) {
  if (!v->ctx) return 0;
  const uint64_t t0 = tf_ticks();
  int rc = HAP_compute_res_release(v->ctx);
  v->release_ticks = tf_ticks() - t0;
  v->ctx = 0; v->ptr = nullptr; v->size = 0;
  return rc;
}
