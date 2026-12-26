// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2025 Otto Pflüger
 */

#include <linux/arm-smccc.h>
#include <linux/cpufreq.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#define SPRD_CPUFREQ_MIN_TEMPERATURE	(-274)

#define SPRD_SIP_SVC_DVFS_REV						\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0600))

#define SPRD_SIP_SVC_DVFS_ENABLE					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0601))

#define SPRD_SIP_SVC_DVFS_TABLE_UPDATE					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0602))

#define SPRD_SIP_SVC_DVFS_STEP_SET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0603))

#define SPRD_SIP_SVC_DVFS_MARGIN_SET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0604))

#define SPRD_SIP_SVC_DVFS_FREQ_SET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0605))

#define SPRD_SIP_SVC_DVFS_FREQ_GET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0606))

#define SPRD_SIP_SVC_DVFS_PAIR_GET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0607))

#define SPRD_SIP_SVC_DVFS_PMIC_SET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0608))

#define SPRD_SIP_SVC_DVFS_BIN_SET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x0609))

#define SPRD_SIP_SVC_DVFS_VERSION_SET					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x060a))

#define SPRD_SIP_SVC_DVFS_INIT						\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x060b))

#define SPRD_SIP_SVC_DVFS_DEBUG_INIT					\
	(ARM_SMCCC_CALL_VAL(ARM_SMCCC_FAST_CALL,			\
			    ARM_SMCCC_SMC_32,				\
			    ARM_SMCCC_OWNER_SIP,			\
			    0x060c))

#define SPRD_CPUFREQ_MAX_CLUSTERS	2

struct sprd_cpufreq_data {
	struct device *cpu_dev;
	struct cpufreq_policy *policy;
	u32 cluster;
	/* voltage in uV for each index of policy->freq_table */
	unsigned long *volt;
	unsigned int num;
	/* index requested by the governor and index currently set */
	unsigned int req;
	unsigned int cur;
};

/*
 * On UMS9230 both clusters are supplied by the same regulator (DCDC_CPU),
 * but the firmware programs the voltage of the cluster that is being
 * switched and ignores the needs of the other one. Lowering one cluster
 * while the other runs at a high frequency therefore undervolts the other
 * cluster, which shows up as random bit flips, Oopses and panics.
 *
 * Couple the clusters: every cluster is kept at an index whose voltage is
 * at least the highest voltage requested by any cluster (as far as its
 * table and its policy limit allow), and the cluster with the highest
 * voltage is always programmed last, so the last voltage written to the
 * shared regulator is always sufficient for all CPUs.
 *
 * The firmware only programs the regulator when the voltage of the cluster
 * being switched changes. If the highest cluster has to stay where it is
 * after a lower one was switched, it is moved to a neighbouring index with
 * a different voltage and back to make the firmware restore its voltage.
 */
static bool couple_clusters = true;
module_param(couple_clusters, bool, 0644);
MODULE_PARM_DESC(couple_clusters,
		 "Keep the shared CPU supply high enough for all clusters (default: on)");

static unsigned int couple_raises;
module_param(couple_raises, uint, 0444);
MODULE_PARM_DESC(couple_raises,
		 "Number of times a cluster was kept above its requested index");

static unsigned int couple_refreshes;
module_param(couple_refreshes, uint, 0444);
MODULE_PARM_DESC(couple_refreshes,
		 "Number of times the voltage of the highest cluster was restored");

static unsigned int min_volt_uv;
module_param(min_volt_uv, uint, 0644);
MODULE_PARM_DESC(min_volt_uv,
		 "Minimum shared CPU rail voltage floor in uV (0 = table default)");

static DEFINE_MUTEX(sprd_cpufreq_lock);
static struct sprd_cpufreq_data *sprd_clusters[SPRD_CPUFREQ_MAX_CLUSTERS];

static int sprd_cpufreq_write(struct sprd_cpufreq_data *data,
			      unsigned int index)
{
	struct arm_smccc_res res;

	arm_smccc_smc(SPRD_SIP_SVC_DVFS_FREQ_SET, data->cluster,
		      index, 0, 0, 0, 0, 0, &res);
	if (res.a0)
		return -EINVAL;

	data->cur = index;
	return 0;
}

static int sprd_cpufreq_refresh(struct sprd_cpufreq_data *data,
				 unsigned int index)
{
	struct cpufreq_frequency_table *tbl = data->policy->freq_table;
	unsigned int max = READ_ONCE(data->policy->max);
	unsigned long v = data->volt[index];
	unsigned int other = index;
	int i, ret;

	/*
	 * The firmware only programs the regulator when the voltage of the
	 * cluster changes, so the neighbour must have a different voltage.
	 * Prefer a step up: a step down would dip the shared voltage.
	 */
	for (i = index + 1; i < data->num && tbl[i].frequency <= max; i++) {
		if (data->volt[i] != v) {
			other = i;
			break;
		}
	}
	/*
	 * Never step DOWN during refresh: dipping DCDC_CPU even briefly
	 * causes bit flips on KL4. Only allow a short step UP (above policy
	 * max if necessary) to trigger a firmware voltage restore.
	 */
	if (other == index) {
		for (i = index + 1; i < data->num; i++) {
			if (data->volt[i] > v) {
				other = i;
				break;
			}
		}
	}
	if (other == index) {
		dev_warn_once(data->cpu_dev,
			      "no higher-voltage index to refresh %lu uV safely\n", v);
		return 0;
	}

	ret = sprd_cpufreq_write(data, other);
	if (ret)
		return ret;

	couple_refreshes++;
	return sprd_cpufreq_write(data, index);
}

static unsigned int sprd_cpufreq_floor(struct sprd_cpufreq_data *data,
				       unsigned long vmin)
{
	struct cpufreq_frequency_table *tbl = data->policy->freq_table;
	unsigned int max = READ_ONCE(data->policy->max);
	unsigned int i, limit = data->num - 1;

	/* never go above the current limit of this cluster (e.g. thermal) */
	while (limit > data->req && tbl[limit].frequency > max)
		limit--;

	for (i = data->req; i < limit; i++)
		if (data->volt[i] >= vmin)
			return i;

	return limit;
}

static int sprd_cpufreq_apply(void)
{
	unsigned int target[SPRD_CPUFREQ_MAX_CLUSTERS];
	bool done[SPRD_CPUFREQ_MAX_CLUSTERS] = { };
	struct sprd_cpufreq_data *data;
	bool written = false, new_volt;
	unsigned long vmax = min_volt_uv;
	int i, j, cnt = 0, top = -1, ret;
	bool top_can_refresh = true;

	for (i = 0; i < SPRD_CPUFREQ_MAX_CLUSTERS; i++) {
		if (!sprd_clusters[i])
			continue;
		if (sprd_clusters[i]->volt[sprd_clusters[i]->req] >= vmax) {
			vmax = sprd_clusters[i]->volt[sprd_clusters[i]->req];
			top = i;
		}
		cnt++;
	}

	for (i = 0; i < SPRD_CPUFREQ_MAX_CLUSTERS; i++) {
		if (!sprd_clusters[i])
			continue;
		target[i] = sprd_cpufreq_floor(sprd_clusters[i], vmax);
		if (target[i] != sprd_clusters[i]->req)
			couple_raises++;
	}

	if (top >= 0) {
		struct sprd_cpufreq_data *td = sprd_clusters[top];
		unsigned long tv = td->volt[target[top]];
		unsigned int k;

		top_can_refresh = false;
		for (k = target[top] + 1; k < td->num; k++) {
			if (td->volt[k] > tv) {
				top_can_refresh = true;
				break;
			}
		}
	}

	/* program in order of rising voltage, the highest one last */
	for (j = 0; j < cnt; j++) {
		int best = -1;

		for (i = 0; i < SPRD_CPUFREQ_MAX_CLUSTERS; i++) {
			if (!sprd_clusters[i] || done[i])
				continue;
			if (best < 0 || sprd_clusters[i]->volt[target[i]] <
					sprd_clusters[best]->volt[target[best]])
				best = i;
		}
		if (best < 0)
			break;
		done[best] = true;

		data = sprd_clusters[best];
		new_volt = data->cur == UINT_MAX ||
			   data->volt[data->cur] != data->volt[target[best]];

		if (j + 1 < cnt && !top_can_refresh &&
		    data->volt[target[best]] < vmax) {
			/* Top cluster cannot refresh upward: never dip DCDC_CPU. */
			continue;
		}

		if (target[best] != data->cur) {
			ret = sprd_cpufreq_write(data, target[best]);
			if (ret)
				return ret;
		}

		if (j + 1 < cnt) {
			/* a lower cluster changed the shared voltage */
			written |= new_volt;
		} else if (written && !new_volt) {
			/*
			 * The highest cluster kept its voltage, so the firmware
			 * did not program it again: restore it.
			 */
			ret = sprd_cpufreq_refresh(data, target[best]);
			if (ret)
				return ret;
		}
	}

	return 0;
}

static int sprd_cpufreq_set_target(struct cpufreq_policy *policy,
				   unsigned int index)
{
	struct sprd_cpufreq_data *data = policy->driver_data;
	int ret;

	if (!data->volt)
		return sprd_cpufreq_write(data, index);

	mutex_lock(&sprd_cpufreq_lock);
	data->req = index;
	if (couple_clusters)
		ret = sprd_cpufreq_apply();
	else
		ret = sprd_cpufreq_write(data, index);
	mutex_unlock(&sprd_cpufreq_lock);

	return ret;
}

static void sprd_cpufreq_couple_add(struct cpufreq_policy *policy,
				    unsigned long *freqs,
				    unsigned long *volts,
				    unsigned int length,
				    unsigned int init_khz)
{
	struct sprd_cpufreq_data *data = policy->driver_data;
	struct cpufreq_frequency_table *pos;
	unsigned int i, n = 0;

	if (data->cluster >= SPRD_CPUFREQ_MAX_CLUSTERS)
		return;

	cpufreq_for_each_entry(pos, policy->freq_table)
		n++;

	data->volt = kcalloc(n, sizeof(*data->volt), GFP_KERNEL);
	if (!data->volt)
		return;

	/* unknown until the first write, so that one always happens */
	data->cur = UINT_MAX;
	data->req = 0;

	n = 0;
	cpufreq_for_each_entry(pos, policy->freq_table) {
		for (i = 0; i < length; i++)
			if (freqs[i] / 1000 == pos->frequency)
				data->volt[n] = volts[i];
		if (!data->volt[n]) {
			dev_warn(data->cpu_dev,
				 "no voltage for %u kHz, not coupling clusters\n",
				 pos->frequency);
			kfree(data->volt);
			data->volt = NULL;
			return;
		}
		if (pos->frequency == init_khz)
			data->req = n;
		n++;
	}
	data->num = n;

	mutex_lock(&sprd_cpufreq_lock);
	sprd_clusters[data->cluster] = data;
	mutex_unlock(&sprd_cpufreq_lock);
}

static unsigned int sprd_cpufreq_get_freq(unsigned int cpu)
{
	struct cpufreq_policy *policy = cpufreq_cpu_get_raw(cpu);
	struct sprd_cpufreq_data *data;
	struct arm_smccc_res res;

	if (!policy)
		return 0;

	data = policy->driver_data;

	arm_smccc_smc(SPRD_SIP_SVC_DVFS_FREQ_GET, data->cluster,
		      0, 0, 0, 0, 0, 0, &res);
	if (res.a0)
		return 0;

	do_div(res.a1, 1000);

	return (u32)res.a1;
}

static int sprd_cpufreq_table_init(struct cpufreq_policy *policy,
				   int temperature)
{
	struct sprd_cpufreq_data *data = policy->driver_data;
	unsigned long *freqs = NULL, *volts = NULL;
	struct arm_smccc_res res;
	unsigned int i, length, init_khz;
	int ret;

	arm_smccc_smc(SPRD_SIP_SVC_DVFS_TABLE_UPDATE, data->cluster,
		      temperature, 0, 0, 0, 0, 0, &res);
	if (res.a0) {
		dev_err(data->cpu_dev,
			"failed to get table for temperature %d\n",
			temperature);
		return -EINVAL;
	}

	length = res.a1;

	freqs = kcalloc(length, sizeof(*freqs), GFP_KERNEL);
	volts = kcalloc(length, sizeof(*volts), GFP_KERNEL);
	if (!freqs || !volts) {
		ret = -ENOMEM;
		goto out;
	}

	for (i = 0; i < length; i++) {
		arm_smccc_smc(SPRD_SIP_SVC_DVFS_PAIR_GET, data->cluster,
			      i, 0, 0, 0, 0, 0, &res);
		if (res.a0) {
			dev_err(data->cpu_dev, "failed to get freq %d\n", i);
			ret = -EINVAL;
			goto out;
		}

		freqs[i] = res.a1;
		volts[i] = res.a2;

		dev_info(data->cpu_dev, "cluster %u [%d] %lu Hz @ %lu uV\n",
			 data->cluster, i, res.a1, res.a2);

		ret = dev_pm_opp_add(data->cpu_dev, res.a1, res.a2);
		if (ret) {
			dev_warn(data->cpu_dev, "failed to add freq %lu: %d\n",
				 res.a1, ret);
		}
	}

	arm_smccc_smc(SPRD_SIP_SVC_DVFS_FREQ_GET, data->cluster,
		      0, 0, 0, 0, 0, 0, &res);
	if (res.a0) {
		dev_err(data->cpu_dev, "failed to get initial frequency\n");
		ret = -EINVAL;
		goto out;
	}

	dev_dbg(data->cpu_dev, "initial frequency: %lu\n", res.a1);
	init_khz = res.a1 / 1000;

	arm_smccc_smc(SPRD_SIP_SVC_DVFS_ENABLE, data->cluster,
		      0, 0, 0, 0, 0, 0, &res);
	if (res.a0) {
		dev_err(data->cpu_dev, "failed to enable DVFS\n");
		ret = -EINVAL;
		goto out;
	}

	ret = dev_pm_opp_init_cpufreq_table(data->cpu_dev, &policy->freq_table);
	if (ret) {
		dev_err(data->cpu_dev, "failed to init cpufreq table\n");
		goto out;
	}

	sprd_cpufreq_couple_add(policy, freqs, volts, length, init_khz);
	ret = 0;
out:
	kfree(freqs);
	kfree(volts);
	return ret;
}

static int sprd_cpufreq_init(struct cpufreq_policy *policy)
{
	struct device *cpufreq_dev = cpufreq_get_driver_data();
	struct sprd_cpufreq_data *data;
	struct of_phandle_args args;
	struct device *cpu_dev;
	struct device_node *np;
	int ret, temperature;
	u32 val;

	cpu_dev = get_cpu_device(policy->cpu);
	if (!cpu_dev)
		return -ENODEV;

	ret = of_perf_domain_get_sharing_cpumask(policy->cpu,
						 "performance-domains",
						 "#performance-domain-cells",
						 policy->cpus, &args);
	of_node_put(args.np);
	if (ret)
		return ret;

	data = kzalloc(sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	data->cpu_dev = cpu_dev;
	data->policy = policy;
	data->cluster = args.args[0];

	policy->driver_data = data;
	policy->dvfs_possible_from_any_cpu = true;

	for_each_available_child_of_node(cpufreq_dev->of_node, np) {
		ret = of_property_read_u32(np, "reg", &val);
		if (!ret && val == args.args[0])
			break;
	}

	if (!np) {
		dev_err(cpu_dev, "cluster %d not found\n", args.args[0]);
		kfree(data);
		return -ENODEV;
	}

	ret = of_property_read_u32(np, "sprd,transition-delay-us", &val);
	if (!ret)
		policy->transition_delay_us = val;

	ret = of_property_read_u32(np, "sprd,default-temperature", &val);
	if (!ret)
		temperature = val;
	else
		temperature = SPRD_CPUFREQ_MIN_TEMPERATURE;

	ret = sprd_cpufreq_table_init(policy, temperature);
	if (ret) {
		dev_pm_opp_remove_all_dynamic(cpu_dev);
		kfree(data);
		return ret;
	}

	dev_pm_opp_set_sharing_cpus(cpu_dev, policy->cpus);

	return 0;
}

static void sprd_cpufreq_exit(struct cpufreq_policy *policy)
{
	struct sprd_cpufreq_data *data = policy->driver_data;

	mutex_lock(&sprd_cpufreq_lock);
	if (data->cluster < SPRD_CPUFREQ_MAX_CLUSTERS &&
	    sprd_clusters[data->cluster] == data)
		sprd_clusters[data->cluster] = NULL;
	mutex_unlock(&sprd_cpufreq_lock);
	kfree(data->volt);

	dev_pm_opp_free_cpufreq_table(data->cpu_dev, &policy->freq_table);
	dev_pm_opp_remove_all_dynamic(data->cpu_dev);
	kfree(data);
}

static struct cpufreq_driver sprd_cpufreq_driver = {
	.name = "sprd",
	.flags = CPUFREQ_HAVE_GOVERNOR_PER_POLICY |
		 CPUFREQ_NEED_INITIAL_FREQ_CHECK |
		 CPUFREQ_IS_COOLING_DEV,
	.verify = cpufreq_generic_frequency_table_verify,
	.target_index = sprd_cpufreq_set_target,
	.get = sprd_cpufreq_get_freq,
	.init = sprd_cpufreq_init,
	.exit = sprd_cpufreq_exit,
	.register_em = cpufreq_register_em_with_opp,
	.set_boost = cpufreq_boost_set_sw,
};

static int sprd_cpufreq_cluster_init(struct device *dev,
				     struct device_node *np,
				     bool first_cluster)
{
	struct arm_smccc_res res;
	struct nvmem_cell *cell;
	u32 cluster, val;
	u64 version;
	size_t len;
	u8 *buf;
	int ret;

	ret = of_property_read_u32(np, "reg", &cluster);
	if (ret)
		return 0;

	ret = of_property_read_u32(np, "sprd,voltage-step", &val);
	if (!ret) {
		arm_smccc_smc(SPRD_SIP_SVC_DVFS_STEP_SET, cluster,
			      val, 0, 0, 0, 0, 0, &res);
		if (res.a0) {
			dev_err(dev, "%pOF: failed to set step\n", np);
			return -EINVAL;
		}
	}

	ret = of_property_read_u32(np, "sprd,voltage-margin", &val);
	if (!ret) {
		arm_smccc_smc(SPRD_SIP_SVC_DVFS_MARGIN_SET, cluster,
			      val, 0, 0, 0, 0, 0, &res);
		if (res.a0) {
			dev_err(dev, "%pOF: failed to set margin\n", np);
			return -EINVAL;
		}
	}

	ret = of_property_read_u32(np, "sprd,pmic-type", &val);
	if (!ret) {
		arm_smccc_smc(SPRD_SIP_SVC_DVFS_PMIC_SET, cluster,
			      val, 0, 0, 0, 0, 0, &res);
		if (res.a0) {
			dev_err(dev, "%pOF: failed to set pmic type\n", np);
			return -EINVAL;
		}
	}

	/*
	 * This is not just for debugging, it is required as part of
	 * the fixed initialization sequence.
	 */
	if (first_cluster) {
		arm_smccc_smc(SPRD_SIP_SVC_DVFS_DEBUG_INIT,
			      0, 0, 0, 0, 0, 0, 0, &res);
		if (res.a0) {
			dev_err(dev, "failed to call DVFS_DEBUG_INIT\n");
			return -EINVAL;
		}
	}

	cell = of_nvmem_cell_get(np, "dvfs_bin");
	if (IS_ERR(cell))
		return dev_err_probe(dev, PTR_ERR(cell),
				     "%pOF: failed to get DVFS bin\n", np);

	buf = nvmem_cell_read(cell, &len);
	if (IS_ERR(buf)) {
		dev_err(dev, "%pOF: failed to read DVFS bin\n", np);
		nvmem_cell_put(cell);
		return PTR_ERR(buf);
	}

	dev_dbg(dev, "%pOF: DVFS bin is %d\n", np, *buf);

	arm_smccc_smc(SPRD_SIP_SVC_DVFS_BIN_SET, cluster,
		      *buf, 0, 0, 0, 0, 0, &res);
	kfree(buf);
	nvmem_cell_put(cell);
	if (res.a0) {
		dev_err(dev, "%pOF: failed to set DVFS bin\n", np);
		return -EINVAL;
	}

	ret = of_property_read_u64(dev->of_node, "sprd,soc-version", &version);
	if (!ret) {
		arm_smccc_smc(SPRD_SIP_SVC_DVFS_VERSION_SET, cluster,
			      version, 0, 0, 0, 0, 0, &res);
		if (res.a0) {
			dev_err(dev, "%pOF: failed to set SoC version\n", np);
			return -EINVAL;
		}
	}

	return 0;
}

static int sprd_cpufreq_probe(struct platform_device *pdev)
{
	struct arm_smccc_res res;
	struct device_node *np;
	bool first_cluster = true;
	int ret;

	for_each_available_child_of_node(pdev->dev.of_node, np) {
		ret = sprd_cpufreq_cluster_init(&pdev->dev, np, first_cluster);
		if (ret)
			return ret;
		first_cluster = false;
	}

	arm_smccc_smc(SPRD_SIP_SVC_DVFS_INIT,
		      0, 0, 0, 0, 0, 0, 0, &res);
	if (res.a0) {
		dev_err(&pdev->dev, "failed to initialize DVFS\n");
		return -EINVAL;
	}

	sprd_cpufreq_driver.driver_data = &pdev->dev;

	return cpufreq_register_driver(&sprd_cpufreq_driver);
}

static const struct of_device_id sprd_cpufreq_of_match[] = {
	{ .compatible = "sprd,cpufreq-v2" },
	{ }
};
MODULE_DEVICE_TABLE(of, sprd_cpufreq_of_match);

static struct platform_driver sprd_cpufreq_platform_driver = {
	.probe = sprd_cpufreq_probe,
	.driver = {
		.name = "sprd-cpufreq-v2",
		.of_match_table = sprd_cpufreq_of_match,
	},
};
module_platform_driver(sprd_cpufreq_platform_driver);

MODULE_DESCRIPTION("Spreadtrum/Unisoc cpufreq v2 driver");
MODULE_LICENSE("GPL");
