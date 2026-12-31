"""Reproduce the Wren rank-two readout from the direction probe.

Keep the eight training groups separate. Penalize high-frequency error
orthogonal to the target so added uncorrelated noise cannot earn contrast.
"""

import finch_fit as base
import numpy as np
import recurrent_finch as finch
import recurrent_wren as wren


def matrices(g):
    # losses projection of residual orthogonal to target
    z = g[:, 3]
    proj = z[:, :, -1, None] * z[:, None, -1, :] / z[:, -1, -1, None, None]
    orth = z - proj
    G = np.concatenate([g, orth[:, None]], axis=1)
    G = G / np.maximum(G[:, :, -2, -2, None, None], 0.04)
    return G, z[:, -1, :288] / z[:, -1, -1, None]


def init():
    p = finch.profile()["weights"]
    return np.r_[np.ravel(p["left"]), np.ravel(p["right"])] * np.sqrt(0.47)


def fit(g):
    if (
        g.shape != (8, 4, 290, 290)
        or not np.isfinite(g).all()
        or (g[:, 3, -1, -1] <= 0).any()
    ):
        raise ValueError("invalid moments")
    from scipy.optimize import minimize

    residual_weight, contrast_weight, rank, penalty, reg = 4, 8, 2, 350, 0.001
    # Factor scales absorb Finch's final gain. Measure all changes against
    # the previous projection using the same captured basis and gate.
    G, cor = matrices(g)
    mat = G[:, :, :288, :288].copy().reshape(-1, 288, 288)
    u = G[:, :, :288, 288].copy().reshape(-1, 288)
    p = init()
    x0 = (p[:48].reshape(24, 2) @ p[48:].reshape(2, 12)).ravel()
    initial = (mat @ x0 + 2 * u) @ x0
    coeff = np.array([1.0, 1.5, 6.0, 1.1, residual_weight])
    # Main, reverse and two steeper paths, first sharp and then averaged.
    importance = np.array([1, 1, 0.01, 0.01, 1.0, 1.0, 0.01, 0.01])
    A = (importance[:, None] * coeff).ravel()
    scales = np.array([1.0, 1.0, 4.0, 1.0, 0.65]) * penalty
    # Soft budgets on image, adjacent, cycle, high-pass and residual MSE.
    target = np.tile([0.0, 0.0, 0.0, 0.0, -0.02], (8, 1))
    target[2:, 4] = 0.0
    target[0, 2] = -0.030
    target[1, 2] = -0.020
    rates = (importance[:, None] * scales).ravel()
    B = contrast_weight * cor[:2].mean(0)
    goal = cor @ x0 + np.array([0.004, 0.004, 0, 0, 0, 0, 0, 0])

    def func(z):
        l = z[: 24 * rank].reshape(24, rank)
        d = z[24 * rank :].reshape(rank, 12)
        x = (l @ d).ravel()
        M = mat @ x
        change = (M + 2 * u) @ x - initial
        slack = np.maximum(change - target.ravel(), 0.0)
        ct = np.maximum(goal - cor @ x, 0.0) * np.array([1, 1, 0, 0, 1, 1, 0, 0])
        val = (
            A @ change - B @ x + rates @ (slack**2) + reg * (x @ x) + 10000 * (ct @ ct)
        )
        grad = (
            (A + 2 * rates * slack) @ (2 * (M + u)) - B + 2 * reg * x - 20000 * ct @ cor
        ).reshape(24, 12)
        return val, np.r_[(grad @ d.T).ravel(), (l.T @ grad).ravel()]

    opt = minimize(
        func, p, jac=True, method="L-BFGS-B", options={"ftol": 1e-11, "maxiter": 400}
    )
    if not np.isfinite(opt.fun) or not (opt.success or opt.nit == 400):
        raise ValueError(opt.message)
    return {
        "left": opt.x[:48].reshape(24, 2).tolist(),
        "right": opt.x[48:].reshape(2, 12).tolist(),
    }


if __name__ == "__main__":
    base.main(direction=True, trainer=fit, model=wren, description=__doc__)
